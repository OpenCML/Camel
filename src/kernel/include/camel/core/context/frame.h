// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/frame_activities.h"
#include "camel/core/frame_layout.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata.h"
#include "camel/core/rtdata/aggregate.h"
#include "camel/core/rtdata/slot_contract.h"
#include "camel/utils/log.h"
#include "camel/utils/type.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>
#include <string_view>

namespace camel::core::error {
class FaultState;
}

namespace camel::core::context {

namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;
namespace mm     = camel::core::mm;

class FramePool;
class EachFramePool;
class ActiveFrameStore;

/// The position word of a loop-owned base that was registered without naming the loop (the
/// plan's keep transfer removes it by object alone).
inline constexpr uint32_t kFrameNoLoopPosition = ~uint32_t{0};

/// The frame log prints at most this many elements of an array; above the limit the line
/// carries the array's type, address and length. Arrays a diagnostic deals with are small (the
/// test plans' largest printed array has 40 elements), while the collections whose element-wise
/// logging made a Debug run quadratic are thousands (: 5,000 and 10,000 elements). 64 keeps
/// every small array whole and still bounds one line to 64 elements.
inline constexpr size_t kFrameLogArrayLimit = 64;

/// The fault of a call whose frame does not fit what is left of a frame pool of `poolBytes`: a
/// located MaxRecursionDepthExceeded (the pool is sized for the recursion limit; a recursion of
/// functions with very large frames can fill it before the count is reached). The graph is named
/// through the frame's record, which is where the graph keeps its name for the frame's readers.
[[noreturn]] void
throwFramePoolExhausted(const camel::runtime::FrameLayout *layout, size_t poolBytes);

/// The refusal of a store into dynamic slot `slotIndex` of the graph `graphName` that would put
/// into the slot a value its declared `type` does not take: the reading names the slot's content,
/// the type, the slot and the graph, and the store's own position `site`. The checked build fails
/// the assertion at the store; the shipped build does not call this check (a dynamic store is a
/// hot path), and the cold `GraphDraft::materializeStaticValue` check keeps its own reading in both
/// builds (`camel/core/rtdata/slot_contract.h#requireSlotFitsType`).
[[noreturn]] void throwMisplacedFrameValue(
    std::string_view graphName, size_t slotIndex, slot_t value, const camel::core::type::Type *type,
    const std::source_location &site);

class Frame : public rtdata::Object {
  public:
    static consteval size_t layoutOffset() { return 0; }
    static consteval size_t nextOffset() { return sizeof(void *); }
    static consteval size_t dynamicAreaOffset() { return sizeof(void *) * 4; }

    ~Frame() override;

    // Runtime graph identity is the primary execution carrier. The frame holds the graph's record
    // (camel/core/frame_layout.h) and not the graph's definition: `graph` is the one field of
    // that record names, and it is the record that keeps the name current.
    camel::runtime::GCGraph *graph() { return layout_ != nullptr ? layout_->graph : nullptr; }
    const camel::runtime::GCGraph *graph() const {
        return layout_ != nullptr ? layout_->graph : nullptr;
    }
    camel::runtime::GCGraph *runtimeGraph() { return graph(); }
    const camel::runtime::GCGraph *runtimeGraph() const { return graph(); }

    // The frame's own record, which is the graph version's: it is made with the graph, freed in
    // `~GCGraph` and a collection never moves it (camel/core/frame_layout.h). A call site
    // borrows the version's execution plan from it, so no operator call takes a count of its own;
    // `planOf` (camel/execute/operator_call.h) is the reader.
    const camel::runtime::FrameLayout *frameLayout() const { return layout_; }

    /// Whether this frame's slots hold the producer references the plan's count gives back at each
    /// value's last use (design: value representation, section 1.4). Set by the frame pools of the
    /// node VM, fvm and the macro evaluator and by a counting active-frame store. Only a graph with
    /// a counted slot (`FrameLayout::hasCountedSlots`) gives its frames a count to hold; a frame
    /// of a graph whose slots are all immediate values leaves this unset, so it pays neither the
    /// count bookkeeping on acquire and release nor the slot-write settle.
    bool holdsCounts() const noexcept { return holdsCountsInFrame(); }
    void markHoldsCounts() noexcept { markHoldsCountsInFrame(); }

    /// Whether this frame owns the counted closure captures it received when an indirect tail call
    /// replaced its caller. The caller's function value is released before the target runs, so
    /// the target frame takes those captures from the function's tuple and gives them back when
    /// it ends. A frame filled by an ordinary call keeps borrowing them from the caller's function
    /// value and does not set this.
    bool ownsClosureCaptures() const noexcept { return ownsClosureCapturesInFrame(); }
    void markClosureCapturesOwned() noexcept { markClosureCapturesOwnedInFrame(); }

    /// Gives back the references this frame still holds in the slots the plan names: a value whose
    /// last-use row has not run (a fault, an abandoned activation). A slot the plan already
    /// released is empty and is skipped; a slot that was never the frame's (an argument, a closure)
    /// is not named by the plan and is not touched. A frame that owns closure captures also gives
    /// those back here, whether it reached its own end or was abandoned. Defined in
    /// kernel/runtime/exec_plan_store.cpp, which can name the plan's types without putting them in
    /// the core layer.
    ///
    /// The sweep is the same however the frame ends: the rows have emptied every slot on the path
    /// that reaches the frame's end, and an activation that left early gives back what it still
    /// holds.
    void releaseHeldCounts(bool normalEnd = false) noexcept;

    /// A new value comes to a slot that held an old one: the slot's own reference for the old
    /// value comes back here, before the new value is stored. Only a write that lands on a slot a
    /// blocked node left full does anything: the rows empty every slot on the path that runs them.
    /// A view is not a counted value. The last value in a slot is `releaseHeldCounts`' business.
    /// Defined beside it in kernel/runtime/exec_plan_store.cpp for the same layer reason.
    void releaseReplacedCountedValue(size_t index, slot_t oldValue) noexcept;

    /// Moves the value in slot `from` into slot `to` without counting it: the target slot first
    /// settles the value it held the way a write does (the reference that slot owned comes back),
    /// then the word and the unreturned copies of `from` move to `to`, and `from` is emptied
    /// without a settle. The reference the source slot owned is the target slot's now, so a Move
    /// neither retains nor gives back: only the target's old value, if any, is given back.
    /// `from == to` changes nothing. Defined beside `releaseHeldCounts`.
    void moveSlot(data_idx_t from, data_idx_t to) noexcept;

    /// The same move across frames: the value in `source`'s slot `from` lands in this frame's
    /// slot `to` (an argument in a callee's formal, a result in the caller's slot). This frame's
    /// slot settles its own old value, the word and the unreturned copies of the source slot move
    /// here, and the source slot is emptied without a settle. Defined beside `releaseHeldCounts`.
    void moveSlotFrom(Frame &source, data_idx_t from, data_idx_t to) noexcept;

    /// Takes a slot's word out without settling it: the slot is emptied and the reference it held
    /// travels with the word. A graph's Return row hands its result out this way (a Move to
    /// Return, camel/execute/slot_exec.cpp `applySlotRowsAtEnd`): the caller's result slot takes
    /// the word as it stands, and its write settles the value that slot held. The word is the
    /// caller's from here on, so the frame that returned no longer holds a reference in the slot
    /// and its release does not give one back. Defined beside `releaseHeldCounts`.
    slot_t takeSlot(data_idx_t from) noexcept;

    /// Sets every loop's round slot to -1 when a frame is acquired for its graph. A loop the frame
    /// never enters has no `loopBegin` to write 0 and no `loopEnd` to write -1, so without this the
    /// frame's old memory would be read as a round count by `applyRefEntriesOfOpenLoops` (the loop
    /// exit rows must only run for loops the frame is inside). Started loops still write 0 at
    /// `loopBegin`; stopped loops still write -1. Defined beside `releaseHeldCounts` in
    /// kernel/runtime/exec_plan_store.cpp for the same layer reason; every frame acquisition path
    /// calls it (`FramePool`, `ActiveFrameStore`, `EachFramePool`). It is not `noexcept`: the
    /// plan it attaches for a layout that can run is the store's to refuse, and a refusal leaves
    /// through the acquisition to the pass that acquired the frame for the walk, which reports it.
    void initializeLoopRounds();

    // These two stay inline: `codeAt`, `typeAt`, `get` and `set` reach them, and the interpreter
    // runs those for every node it executes -- a static-area operand or a typed read costs one
    // call per instruction if the layout lookup is out of line. They read the frame's own record
    // (camel/core/frame_layout.h), so this header does not need `runtime/graph.h`.
    const type::TupleType *runtimeDataLayout() const {
        GUARD(layout_ != nullptr, "Runtime frame has no runtime graph for data layout.");
        return dynamicAreaType_;
    }
    const type::TupleType *staticDataLayout() const {
        GUARD(layout_ != nullptr, "Runtime frame has no runtime graph for static layout.");
        return layout_->staticDataType;
    }
    // Out of line (frame.cpp): its callers are the two debug log lines below, the frame printer,
    // and the virtual machine's fault, recursion-limit and stack-exhaustion paths -- none of them
    // runs per dispatch, so the call it costs buys a smaller header for everyone who includes it.
    const std::string &graphName() const;

    type::TypeCode codeAt(data_idx_t index) const {
        GUARD(index != 0, "Data index is invalid.");
        if (index > 0) {
            size_t idx = static_cast<size_t>(index);
            GUARD(
                idx < dynamicAreaType_->size(),
                std::format(
                    "[{}] Invalid argument index, idx = {}, size = {}",
                    mm::formatAddress(const_cast<Frame *>(this), true),
                    idx,
                    dynamicAreaType_->size()));
            return dynamicAreaType_->codeAt(idx);
        } else {
            size_t idx = static_cast<size_t>(-index);
            GUARD(
                idx < staticArea_->size(),
                std::format(
                    "[{}] Invalid static data index, idx = {}, size = {}",
                    mm::formatAddress(const_cast<Frame *>(this), true),
                    idx,
                    staticArea_->size()));
            return staticDataLayout()->codeAt(idx);
        }
    }

    template <typename T> T *typeAt(data_idx_t index) const {
        GUARD(index != 0, "Data index is invalid.");
        if (index > 0) {
            size_t idx = static_cast<size_t>(index);
            GUARD(
                idx < dynamicAreaType_->size(),
                std::format(
                    "[{}] Invalid argument index, idx = {}, size = {}",
                    mm::formatAddress(const_cast<Frame *>(this), true),
                    idx,
                    dynamicAreaType_->size()));
            type::Type *res = runtimeDataLayout()->typeAt(idx);
            GUARD(res != nullptr, std::format("Type at index {} is null.", idx));
            return tt::as_ptr<T>(res);
        } else {
            size_t idx = static_cast<size_t>(-index);
            GUARD(
                idx < staticArea_->size(),
                std::format(
                    "[{}] Invalid static data index, idx = {}, size = {}",
                    mm::formatAddress(const_cast<Frame *>(this), true),
                    idx,
                    staticArea_->size()));
            type::Type *res = staticDataLayout()->typeAt(idx);
            GUARD(res != nullptr, std::format("Type at index {} is null.", idx));
            return tt::as_ptr<T>(res);
        }
    }

    template <typename T> T get(data_idx_t index) const {
        GUARD(index != 0, "Data index is invalid.");
        T res;
        if (index > 0) {
            size_t idx = static_cast<size_t>(index);
            EXEC_WHEN_DEBUG({
                GUARD(
                    idx < dynamicAreaType_->size(),
                    std::format(
                        "[{}] Invalid argument index, idx = {}, size = {}",
                        mm::formatAddress(const_cast<Frame *>(this), true),
                        idx,
                        dynamicAreaType_->size()));
                // A slot never written holds DeadSlot (the fill of a fresh Debug bump
                // allocation) or kDebugUninitializedSlot (the fill a Debug frame store gives a
                // frame before use). NullSlot is a legitimate empty element and stays readable.
                GUARD(
                    dynamicArea_[idx] != mm::kDebugUninitializedSlot &&
                        dynamicArea_[idx] != DeadSlot,
                    std::format(
                        "[{}] Accessing uninitialized slot: idx = {}",
                        mm::formatAddress(const_cast<Frame *>(this), true),
                        index));
            });
            res = rtdata::fromSlot<T>(dynamicArea_[idx]);
        } else {
            size_t idx = static_cast<size_t>(-index);
            EXEC_WHEN_DEBUG({
                GUARD(
                    idx < staticArea_->size(),
                    std::format(
                        "[{}] Invalid static data index, idx = {}, size = {}",
                        mm::formatAddress(const_cast<Frame *>(this), true),
                        idx,
                        staticArea_->size()));
            });
            res = staticArea_->get<T>(idx);
        }
        EXEC_WHEN_DEBUG({
            // The text of the value, and reading it at all, is for a log line that is emitted:
            // a frame slot can hold a collection a higher-order operator is still filling (a
            // map re-reads its own result slot every round to write through the relocated
            // pointer), and printing a large array at every round is what turned a 10,000
            // element map into a quadratic Debug run. Arrays above kFrameLogArrayLimit
            // therefore print as their type, address and length.
            if (::Logger::ShouldEmit(::LogLevel::Info, "Frame")) {
                std::ostringstream oss;
                rtdata::printSlotCapped(
                    oss,
                    rtdata::toSlot(res),
                    typeAt<type::Type>(index),
                    kFrameLogArrayLimit);
                CAMEL_LOG_INFO_S(
                    "Frame",
                    "[{}] Getting data of graph <{}> at index {} ({}): {}",
                    mm::formatAddress(const_cast<Frame *>(this), true),
                    graphName(),
                    index,
                    typeCodeToString(codeAt(index)),
                    oss.str());
            }
        });
        return res;
    }

    template <typename T>
    void
    set(data_idx_t index, T value
#ifndef NDEBUG
        ,
        const std::source_location &site = std::source_location::current()
#endif
    ) {
        if (index == 0) {
            // Slot 0 is the canonical "no runtime storage" sentinel. Void-return
            // calls and control-only nodes may still flow through generic write
            // paths, so setting slot 0 must be a no-op rather than a hard error.
            (void)value;
            return;
        }
        EXEC_WHEN_DEBUG({
            // The index and the type, not the value: a set publishes a result, and the result
            // of a higher-order operator is an array (or a struct holding one) that the
            // operator fills *through the loop* after storing it (evalMarkedOperator_map_arr
            // stores it first so a safepoint in the element call keeps it alive). Reading such
            // a value asserts on its unwritten elements and costs a full pass per set. The
            // get line keeps the value; the printer renders an unwritten element as
            // "<uninitialized>" (rtdata/print.cpp).
            if (::Logger::ShouldEmit(::LogLevel::Info, "Frame")) {
                CAMEL_LOG_INFO_S(
                    "Frame",
                    "[{}] Setting data of graph <{}> at index {} ({})",
                    mm::formatAddress(this, true),
                    graphName(),
                    index,
                    typeCodeToString(codeAt(index)));
            }
        });
        if (index > 0) {
            size_t idx = static_cast<size_t>(index);
            EXEC_WHEN_DEBUG({
                GUARD(
                    idx < dynamicAreaType_->size(),
                    std::format(
                        "Invalid argument index, idx = {}, size = {}",
                        idx,
                        dynamicAreaType_->size()));
            });
            slot_t slot = rtdata::toSlot(value);
            // The frame is a GC root traced at every safepoint, so a slot of the dynamic area
            // holds a managed object, never a compact element view: a view lives in the
            // thread-local view ring (one reused cell per slot-wide element, a ring otherwise),
            // which the next element read of the same loop overwrites, and it is not an
            // allocated object (the verifier reports it as "outside managed object regions").
            // The store is the boundary, as it is in Tuple::set and Struct::set; a higher-order
            // operator hands an element of a compact array to its callback through this path.
            // The view test below pays one code comparison for a scalar slot and two loads for a
            // real aggregate.
            const type::TypeCode code = dynamicAreaType_->codes()[idx];
            // A slot holds one word and the frame has no tag for it: what the word is can be read
            // from the value (a scalar, or an object whose kind its header states) but not from
            // the slot. A word of another kind must not reach the view test below or the store:
            // that test reads a Struct/Tuple header, and any other object's header read that way
            // is a kind's bytes misread as a size -- and a scalar read as an object is a
            // dereference of an address that was never a pointer.
            //
            // This check is made in the checked build only. A dynamic store is a hot path, and
            // the shipped build keeps it at the view test below; the checked build still refuses
            // every word that is not what the declared type takes. `materializeStaticValue`'s
            // check, on the cold graph-building path, stays in both builds.
#ifndef NDEBUG
            const type::Type *declared = dynamicAreaType_->typeAt(idx);
            if (CAMEL_UNLIKELY(!rtdata::slotFitsType(slot, declared))) {
                throwMisplacedFrameValue(graphName(), idx, slot, declared, site);
            }
#endif
            // A view is a cell of this thread's view ring (`view.h`, `isViewPointer`): an element
            // of a compact array read as a tuple or a struct is handed out as a view of that
            // element, whose type is the element's own (`Tuple::ViewData::type`). The view test
            // asks the ring whether the word is a view instead of reading its header as the
            // declared type's: a view cell is not a managed object, and the type it was made from
            // need not be the slot's declared one ('field count' of a longer tuple misread as a
            // shorter one is the kind of check the store above makes); a view is materialised as
            // the type it was made from, falling back to the slot's declared type.
            if ((code == type::TypeCode::Struct || code == type::TypeCode::Tuple) &&
                rtdata::isViewPointer(
                    reinterpret_cast<const void *>(static_cast<uintptr_t>(slot)))) {
                const type::Type *viewType = dynamicAreaType_->typeAt(idx);
                if (const auto *object = rtdata::fromSlot<const rtdata::Object *>(slot);
                    object != nullptr) {
                    if (object->kind() == rtdata::ValueKind::Tuple) {
                        const auto *view = static_cast<const ::Tuple *>(object);
                        if (view->isView() && view->viewData() != nullptr &&
                            view->viewData()->type != nullptr) {
                            viewType = view->viewData()->type;
                        }
                    } else if (object->kind() == rtdata::ValueKind::Struct) {
                        const auto *view = static_cast<const ::Struct *>(object);
                        if (view->isView() && view->viewData() != nullptr &&
                            view->viewData()->type != nullptr) {
                            viewType = view->viewData()->type;
                        }
                    }
                }
                slot = rtdata::materializeIfViewAt(std::source_location::current(), slot, viewType);
            }
            // A value the slot held before is no longer the slot's: the reference the slot owns for
            // it comes back where the value is replaced, so the frame's end answers only for the
            // value the slot holds then.
            if (holdsCounts() && dynamicArea_[idx] != slot) {
                releaseReplacedCountedValue(idx, dynamicArea_[idx]);
            }
            dynamicArea_[idx] = slot;
        } else {
            size_t idx = static_cast<size_t>(-index);
            EXEC_WHEN_DEBUG({
                GUARD(
                    idx < staticArea_->size(),
                    std::format(
                        "Invalid static data index, idx = {}, size = {}",
                        idx,
                        staticArea_->size()));
            });
            staticArea_->set<T>(idx, value, staticDataLayout());
        }
    }

    virtual bool
    equals(const rtdata::Object *other, const type::Type *type, bool deep = false) const override {
        return false; // Frames are execution carriers and have no value semantics.
    }

    virtual rtdata::Object *
    clone(mm::IAllocator &allocator, const type::Type *type, bool deep = false) const override {
        return nullptr; // Frames are pool-managed and intentionally non-cloneable.
    }

    virtual void print(std::ostream &os, const type::Type *type) const override {
        (void)type;
        os << "Frame(dynamicSize=" << dynamicAreaType_->size()
           << ", staticSize=" << staticArea_->size() << ")";
    }

    /// The faults this activation has met and the nodes that have no value because of it
    /// (camel/core/error/fault_state.h). Null until the frame's first fault, so a run that never
    /// faults pays one load and does not allocate. The state lives in the frame's tail, after the
    /// slots and the unreturned-copy counts, so the fixed header and the JIT's frame offsets do not
    /// move.
    camel::core::error::FaultState *faultState() noexcept {
        if (layout_ == nullptr) {
            return nullptr;
        }
        return static_cast<camel::core::error::FaultState *>(*faultStateSlot());
    }
    const camel::core::error::FaultState *faultState() const noexcept {
        if (layout_ == nullptr) {
            return nullptr;
        }
        return static_cast<const camel::core::error::FaultState *>(*faultStateSlot());
    }
    /// Makes the state if this frame has none and answers it. Defined in frame.cpp: the state is
    /// made only after a first fault, and every reader of the header would otherwise compile the
    /// allocation and the fault record's layout.
    camel::core::error::FaultState *ensureFaultState();
    void clearFaultState() noexcept;
    void copyFaultStateFrom(const Frame &source);
    slot_t *slotBase() { return dynamicArea_; }
    const slot_t *slotBase() const { return dynamicArea_; }

#ifndef NDEBUG
    /// Fills every dynamic slot with the uninitialized sentinel. The frame stores call this
    /// before clearing the GC slots, so a Debug read of a slot no store wrote is refused at the
    /// access instead of reading whatever the memory held before.
    void fillUninitializedSlotsForDebug() noexcept {
        if (dynamicAreaType_ == nullptr) {
            return;
        }
        std::fill_n(dynamicArea_, dynamicAreaType_->size(), mm::kDebugUninitializedSlot);
    }
#endif

    /// The references the plan prefetched for uses whose give-back row has not run, one count per
    /// dynamic slot, in a tail after the slots. The slot's own reference is not in the table: a
    /// produced value's table starts at zero and the give-back that returns its producing reference
    /// does not subtract; a value whose base reference another owner holds has that reference among
    /// its `copies`, so every give-back to it subtracts. Frames that do not hold
    /// counts never read the tail; a frame that is adopted into a store that holds counts starts at
    /// zero unless its source held counts too.
    void clearUnreturnedCopies() noexcept {
        if (dynamicAreaType_ == nullptr) {
            return;
        }
        std::memset(
            unreturnedCopiesBase(),
            0,
            static_cast<size_t>(dynamicAreaType_->size()) * sizeof(uint32_t));
    }

    void retainUnreturnedCopies(data_idx_t slot, uint32_t count) noexcept {
        if (count == 0 || !hasDynamicSlot(slot)) {
            return;
        }
        unreturnedCopiesBase()[static_cast<size_t>(slot)] += count;
    }

    void consumeUnreturnedCopies(data_idx_t slot, uint32_t count) noexcept {
        if (count == 0 || !hasDynamicSlot(slot)) {
            return;
        }
        uint32_t &copies = unreturnedCopiesBase()[static_cast<size_t>(slot)];
        copies           = copies > count ? copies - count : 0;
    }

    uint32_t unreturnedCopiesAt(data_idx_t slot) const noexcept {
        if (!hasDynamicSlot(slot)) {
            return 0;
        }
        return unreturnedCopiesBase()[static_cast<size_t>(slot)];
    }

    uint32_t takeUnreturnedCopies(data_idx_t slot) noexcept {
        if (!hasDynamicSlot(slot)) {
            return 0;
        }
        uint32_t &copies     = unreturnedCopiesBase()[static_cast<size_t>(slot)];
        const uint32_t taken = copies;
        copies               = 0;
        return taken;
    }

    void copyUnreturnedCopiesFrom(const Frame &source) noexcept {
        const size_t slots = dynamicAreaType_ != nullptr ? dynamicAreaType_->size() : 0;
        if (source.dynamicAreaType_ == nullptr || source.dynamicAreaType_->size() != slots) {
            clearUnreturnedCopies();
            return;
        }
        std::memcpy(
            unreturnedCopiesBase(),
            source.unreturnedCopiesBase(),
            slots * sizeof(uint32_t));
    }

    /// The frame layout's plan-sized ownership storage: a graph's plan says whether a frame ever
    /// needs the borrowed-slot flags and how many non-collecting state loops can own a base at
    /// once. Both are zero for ordinary graphs, whose frames keep the base size.
    bool hasBorrowedFlags() const noexcept {
        return layout_ != nullptr && layout_->loopBorrowedFlags;
    }
    uint32_t loopOwnedCapacity() const noexcept {
        return layout_ != nullptr ? layout_->loopOwnedSlots : 0;
    }

    /// Clears the per-frame ownership marks: every dynamic slot starts unborrowed, no loop owns a
    /// state base yet, and the frame owns no closure captures. A frame is acquired into a
    /// known-empty state before a walk runs it.
    void clearFrameOwnership() noexcept {
        clearClosureCapturesOwnedInFrame();
        if (layout_ == nullptr) {
            return;
        }
        const size_t slots = dynamicAreaType_ != nullptr ? dynamicAreaType_->size() : 0;
        if (slots != 0 && hasBorrowedFlags()) {
            std::memset(borrowedFlagsBase(), 0, slots * sizeof(uint32_t));
        }
        const uint32_t capacity = loopOwnedCapacity();
        if (capacity != 0) {
            *loopOwnedCountBase() = 0;
            std::memset(loopOwnedBasesBase(), 0, sizeof(rtdata::Object *) * capacity);
            std::memset(loopOwnedPositionsBase(), 0, sizeof(uint32_t) * capacity);
        }
    }

    /// Whether the slot holds a reference the frame borrowed and must not give back as a base.
    bool slotIsBorrowed(data_idx_t slot) const noexcept {
        return hasBorrowedFlags() && hasDynamicSlot(slot) &&
               (borrowedFlagsBase()[static_cast<size_t>(slot)] & 1u) != 0;
    }

    void markSlotBorrowed(data_idx_t slot, bool borrowed = true) noexcept {
        if (!hasBorrowedFlags() || !hasDynamicSlot(slot)) {
            return;
        }
        uint32_t &flags = borrowedFlagsBase()[static_cast<size_t>(slot)];
        flags           = borrowed ? (flags | 1u) : (flags & ~1u);
    }

    /// Whether `object` is the current state base of a loop this frame has not handed over or
    /// exited. Its base give-back rows are then the loop's to answer, not the plan's.
    bool loopOwnsBase(const rtdata::Object *object) const noexcept {
        if (object == nullptr || loopOwnedCapacity() == 0) {
            return false;
        }
        const uint32_t count = *loopOwnedCountBase();
        for (uint32_t i = 0; i < count; ++i) {
            if (loopOwnedBasesBase()[i] == object) {
                return true;
            }
        }
        return false;
    }

    /// Registers `object` as the base a loop's current state owns. `position` names the loop node,
    /// so a handover can find the old state even when the round has already overwritten the slot
    /// the state lived in (a delivering loop's state and its round's result share one slot). The
    /// table has the capacity the graph's plan-sized layout gives it; exceeding it is a defect
    /// (the layout and the plan disagree), never a silently dropped entry.
    void addLoopOwnedBase(rtdata::Object *object, uint32_t position = kFrameNoLoopPosition) {
        if (object == nullptr) {
            return;
        }
        const uint32_t capacity = loopOwnedCapacity();
        GUARD(
            capacity != 0,
            std::format(
                "A loop-owned state base was registered in a frame whose layout has no "
                "loop-owned state storage (graph '{}').",
                layout_ != nullptr ? layout_->name : std::string{"<null>"}));
        uint32_t &count = *loopOwnedCountBase();
        for (uint32_t i = 0; i < count; ++i) {
            if (position != kFrameNoLoopPosition && loopOwnedPositionsBase()[i] == position) {
                // The loop's state moved on: the entry at its node names the state the loop owns
                // now. The base of the state the entry named before is the handover's to return
                // (`settleLoopStateAfterHandover`).
                loopOwnedBasesBase()[i] = object;
                return;
            }
        }
        if (position == kFrameNoLoopPosition && loopOwnsBase(object)) {
            return;
        }
        GUARD(
            count < capacity,
            std::format(
                "A frame holds more loop-owned state bases than its plan-sized layout provides: "
                "{} of {} (graph '{}').",
                count,
                capacity,
                layout_ != nullptr ? layout_->name : std::string{"<null>"}));
        loopOwnedBasesBase()[count]     = object;
        loopOwnedPositionsBase()[count] = position;
        ++count;
    }

    /// The state object the loop node at `position` owns, without taking the entry out: a handover
    /// reads the old state here, lets the state update replace the slot, and then replaces the
    /// entry with the state the body returned. Null when the loop owns no base yet, or when
    /// another loop names the same object: that loop's entry answers for the one shared base.
    rtdata::Object *loopOwnedBaseAt(uint32_t position) const noexcept {
        if (loopOwnedCapacity() == 0) {
            return nullptr;
        }
        const uint32_t count = *loopOwnedCountBase();
        for (uint32_t i = 0; i < count; ++i) {
            if (loopOwnedPositionsBase()[i] == position) {
                rtdata::Object *object = loopOwnedBasesBase()[i];
                for (uint32_t j = 0; j < count; ++j) {
                    if (j != i && loopOwnedBasesBase()[j] == object) {
                        return nullptr;
                    }
                }
                return object;
            }
        }
        return nullptr;
    }
    /// Removes `object` from the loop-owned table, giving up every position that names it without
    /// changing its count; the caller transfers that one base to the caller of the frame.
    bool removeLoopOwnedBase(const rtdata::Object *object) noexcept {
        if (object == nullptr || loopOwnedCapacity() == 0) {
            return false;
        }
        uint32_t &count = *loopOwnedCountBase();
        bool removed    = false;
        for (uint32_t i = 0; i < count;) {
            if (loopOwnedBasesBase()[i] == object) {
                loopOwnedBasesBase()[i]     = loopOwnedBasesBase()[count - 1];
                loopOwnedPositionsBase()[i] = loopOwnedPositionsBase()[count - 1];
                --count;
                removed = true;
            } else {
                ++i;
            }
        }
        return removed;
    }

    /// Copies the ownership marks with the frame's slots when a suspended walk adopts it.
    void copyFrameOwnershipFrom(const Frame &source) {
        if (layout_ == nullptr) {
            clearClosureCapturesOwnedInFrame();
            return;
        }
        const size_t slots = dynamicAreaType_ != nullptr ? dynamicAreaType_->size() : 0;
        if (source.dynamicAreaType_ == nullptr || source.dynamicAreaType_->size() != slots ||
            source.loopOwnedCapacity() != loopOwnedCapacity() ||
            source.hasBorrowedFlags() != hasBorrowedFlags()) {
            clearFrameOwnership();
            return;
        }
        if (slots != 0 && hasBorrowedFlags()) {
            std::memcpy(borrowedFlagsBase(), source.borrowedFlagsBase(), slots * sizeof(uint32_t));
        }
        // A frame that owns its closure captures holds them for an activation that may outlive the
        // pool frame it was copied from; the adopted frame takes that ownership with the slots.
        if (source.ownsClosureCaptures()) {
            markClosureCapturesOwned();
        } else {
            clearClosureCapturesOwnedInFrame();
        }
        const uint32_t capacity = loopOwnedCapacity();
        if (capacity == 0) {
            return;
        }
        const uint32_t count = *source.loopOwnedCountBase();
        GUARD(
            count <= capacity,
            std::format(
                "A suspended frame holds more loop-owned state bases than its plan-sized layout "
                "provides: {} of {} (graph '{}').",
                count,
                capacity,
                layout_->name));
        *loopOwnedCountBase() = count;
        for (uint32_t i = 0; i < count; ++i) {
            loopOwnedBasesBase()[i]     = source.loopOwnedBasesBase()[i];
            loopOwnedPositionsBase()[i] = source.loopOwnedPositionsBase()[i];
        }
    }

    // Out of line (frame.cpp): its only callers are the JIT's dump of a frame's slots at a fault
    // (`fvm/jit/runtime/trampoline.cpp`), so no instruction reaches it. Measured with the build's
    // own C++ unit counts: an edit inside this body cost 349 rebuilt units while the body
    // stood here, and 3 with it in the definition (frame.cpp plus the two build stamps that move
    // with any source). No instruction reaches it, so no reader of this header should pay for it.
    void printSlotsTo(std::ostream &os) const;

    virtual void
    updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) override {
        (void)type;
        auto codes              = dynamicAreaType_->codes();
        rtdata::Object **refArr = reinterpret_cast<rtdata::Object **>(dynamicArea_);
        for (size_t i = 0; i < dynamicAreaType_->size(); ++i) {
            if (type::isGCTraced(codes[i])) {
                if (rtdata::Object *&ref = refArr[i]) {
                    type::Type *slotType = dynamicAreaType_->typeAt(i);
                    ref                  = relocate(
                        ref,
                        slotType,
                        rtdata::RefTraceInfo{
                            .owner     = this,
                            .ownerType = dynamicAreaType_,
                            .slotType  = slotType,
                            .ownerKind = "Frame",
                            .slotName  = {},
                            .slotIndex = i,
                        });
                }
            }
        }
    }

  private:
    friend class FramePool;
    friend class EachFramePool;
    // The store of the frames of activations that can be suspended: it allocates one the way the
    // pool allocates its own (`ActiveFrameStore` below).
    friend class ActiveFrameStore;

    // Only frame pools construct frames directly.
    Frame(
        const camel::runtime::FrameLayout *layout, ::Tuple *staticArea,
        const type::TupleType *dynamicAreaType)
        : layout_(layout), next_(nullptr), staticArea_(staticArea),
          dynamicAreaType_(dynamicAreaType) {
        if (layout_ != nullptr) {
            *faultStateSlot() = nullptr;
        }
        // Do not eagerly initialize the dynamic area here. FastVM relies on
        // reusing freshly released frame memory on the hot path, and forcing
        // constructor-time initialization would add avoidable churn. Debug-mode
        // uninitialized-slot diagnostics therefore happen at access sites.
    }

    /// The number of dynamic slot words a frame has room for when its runtime data tuple names
    /// `slots` slots. A tuple that names any slot already has slot 0: `GraphDraft` reserves it as
    /// the "no runtime storage" sentinel (see `set` below), and the compiled back end also keeps
    /// its activation pointer there. A graph with no runtime data tuple at all names none, and the
    /// frame still has that one word -- the compiled back end must be able to write the pointer in
    /// slot 0 of every frame it runs. This is one part of the kernel's frame layout, and
    /// `frameBytesOf` below is the other: a frame's tail starts after the same number of slot and
    /// count words this says. The compiled back end reads this layout; it does not write one.
    static constexpr size_t storageSlotsFor(size_t slots) noexcept {
        return slots == 0 ? 1 : slots;
    }

    /// The tail word that holds the fault state's address, after the slots, the four-byte
    /// unreturned-copy counts, and (when the graph's plan needs them) the borrowed-slot flags.
    /// `frameBytesOf` reserves its bytes and the padding before it.
    void **faultStateSlot() noexcept {
        const size_t slots = storageSlotsFor(
            dynamicAreaType_ != nullptr ? static_cast<size_t>(dynamicAreaType_->size()) : 0);
        std::byte *address =
            reinterpret_cast<std::byte *>(unreturnedCopiesBase()) + sizeof(uint32_t) * slots;
        if (hasBorrowedFlags()) {
            address += sizeof(uint32_t) * slots;
        }
        const uintptr_t aligned = (reinterpret_cast<uintptr_t>(address) + alignof(void *) - 1) &
                                  ~(static_cast<uintptr_t>(alignof(void *)) - 1);
        return reinterpret_cast<void **>(aligned);
    }
    void **faultStateSlot() const noexcept { return const_cast<Frame *>(this)->faultStateSlot(); }
    bool hasDynamicSlot(data_idx_t slot) const noexcept {
        return slot > 0 && dynamicAreaType_ != nullptr &&
               static_cast<size_t>(slot) < dynamicAreaType_->size();
    }

    uint32_t *unreturnedCopiesBase() noexcept {
        const size_t slots = storageSlotsFor(
            dynamicAreaType_ != nullptr ? static_cast<size_t>(dynamicAreaType_->size()) : 0);
        return reinterpret_cast<uint32_t *>(dynamicArea_ + slots);
    }

    /// One flag word per dynamic slot after the unreturned-copy counts: bit 0 says the slot holds a
    /// reference the frame only borrowed (a recipe capture, or the initial state of a stream
    /// round), so no base give-back row may release it. The words sit between the copy counts and
    /// the fault-state pointer; the fault pointer's offset is computed from the same layout.
    uint32_t *borrowedFlagsBase() noexcept {
        if (!hasBorrowedFlags()) {
            return nullptr;
        }
        const size_t slots = storageSlotsFor(
            dynamicAreaType_ != nullptr ? static_cast<size_t>(dynamicAreaType_->size()) : 0);
        return unreturnedCopiesBase() + slots;
    }
    const uint32_t *borrowedFlagsBase() const noexcept {
        return const_cast<Frame *>(this)->borrowedFlagsBase();
    }

    /// The bases a frame's running non-collecting loops hold as their current state. The array
    /// follows the fault-state pointer; the count follows the array. A loop registers the base it
    /// takes at a state handover and removes it when the next state takes over. At frame end the
    /// remaining bases are given back once, after the plan's own held slots (which do not release
    /// them while registered) unless a normal end keeps the loop's value for the caller.
    rtdata::Object **loopOwnedBasesBase() noexcept {
        return reinterpret_cast<rtdata::Object **>(faultStateSlot() + 1);
    }
    rtdata::Object *const *loopOwnedBasesBase() const noexcept {
        return const_cast<Frame *>(this)->loopOwnedBasesBase();
    }
    uint32_t *loopOwnedPositionsBase() noexcept {
        return reinterpret_cast<uint32_t *>(loopOwnedBasesBase() + loopOwnedCapacity());
    }
    const uint32_t *loopOwnedPositionsBase() const noexcept {
        return const_cast<Frame *>(this)->loopOwnedPositionsBase();
    }
    uint32_t *loopOwnedCountBase() noexcept {
        if (loopOwnedCapacity() == 0) {
            return nullptr;
        }
        return reinterpret_cast<uint32_t *>(loopOwnedPositionsBase() + loopOwnedCapacity());
    }
    const uint32_t *loopOwnedCountBase() const noexcept {
        return const_cast<Frame *>(this)->loopOwnedCountBase();
    }

    /// The bytes of everything after the fixed Frame header for a layout with `slots` storage
    /// words: the slots, the unreturned-copy counts, the borrowed flags when the plan needs them,
    /// the fault-state pointer, and the loop-owned bases, positions and count when the plan has
    /// loops that can own state. A frame whose graph needs neither keeps the base layout. The
    /// alignment padding the caller adds covers the pointer alignment before the fault-state
    /// pointer.
    static constexpr size_t
    frameTailBytes(size_t slots, bool borrowedFlags = false, uint32_t loopOwnedSlots = 0) noexcept {
        const size_t storage = storageSlotsFor(slots);
        size_t bytes         = sizeof(slot_t) * storage + sizeof(uint32_t) * storage;
        if (borrowedFlags) {
            bytes += sizeof(uint32_t) * storage;
        }
        // `faultStateSlot` aligns the pointer word within the frame, and the header before this
        // tail has the frame's alignment. Without borrowed flags the slot and copy words can end
        // four bytes short of the pointer alignment; reserve that padding here so a frame with
        // loop-owned slots does not put its count word past the bytes the caller added up.
        bytes = (bytes + alignof(void *) - 1) & ~(static_cast<size_t>(alignof(void *)) - 1);
        bytes += sizeof(void *);
        if (loopOwnedSlots != 0) {
            bytes += sizeof(rtdata::Object *) * loopOwnedSlots + sizeof(uint32_t) * loopOwnedSlots +
                     sizeof(uint32_t);
        }
        return bytes;
    }

    const uint32_t *unreturnedCopiesBase() const noexcept {
        const size_t slots = storageSlotsFor(
            dynamicAreaType_ != nullptr ? static_cast<size_t>(dynamicAreaType_->size()) : 0);
        return reinterpret_cast<const uint32_t *>(dynamicArea_ + slots);
    }

    // The graph's record (camel/core/frame_layout.h), not the graph: a stable pointer the
    // collector never moves, so `next_` and the rest of the frame's fixed part stay put too.
    const camel::runtime::FrameLayout *layout_;
    Frame *next_;
    ::Tuple *staticArea_;                    // Borrowed static area owned by the graph carrier.
    const type::TupleType *dynamicAreaType_; // `layout_->runtimeDataType`, kept for the hot reads.
    slot_t dynamicArea_[];                   // Flexible tail storage for dynamic slots.
};

static_assert(sizeof(camel::runtime::GCGraph *) == sizeof(void *));
static_assert(sizeof(Frame *) == sizeof(void *));
static_assert(sizeof(::Tuple *) == sizeof(void *));
static_assert(sizeof(const type::TupleType *) == sizeof(void *));
static_assert(sizeof(const camel::runtime::FrameLayout *) == sizeof(void *));
static_assert(Frame::layoutOffset() == 0);
static_assert(Frame::nextOffset() == sizeof(void *));
static_assert(Frame::dynamicAreaOffset() == sizeof(void *) * 4);

class FramePool {
  public:
    explicit FramePool(size_t totalSize, bool holdsCounts = false) : holdsCounts_(holdsCounts) {
        base_ = reinterpret_cast<std::byte *>(std::malloc(totalSize));
        if (!base_)
            throw std::bad_alloc();
        end_ = base_ + totalSize;
        top_ = base_;
        // The sentinel at `top_` is a Frame, so it is constructed as one (see _placeSentinel).
        _placeSentinel();
    }

    ~FramePool() {
        unregisterGcTracer();
        if (holdsCounts_) {
            foreach ([this](Frame *frame) { frame->releaseHeldCounts(); })
                ;
        }
        std::free(base_);
    }

    /// The loop-activity table every frame acquired here belongs to: the table of the context whose
    /// pass owns this pool. The pass sets it before the pool acquires a frame; acquiring a frame
    /// writes it into the graph's record so the frame's loop activities reach that context's table.
    void setActivities(camel::core::context::FrameActivities *activities) {
        activities_ = activities;
    }

    void registerGcTracer() {
        if (gcTracerRegistered_) {
            return;
        }
        camel::core::mm::autoSpace().registerExternalRootTracer(
            this,
            "FramePool.activeFrames",
            [this](const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
                traceActiveFrames(relocate);
            });
        gcTracerRegistered_ = true;
    }

    void unregisterGcTracer() {
        if (!gcTracerRegistered_) {
            return;
        }
        camel::core::mm::autoSpace().unregisterExternalRootTracer(this);
        gcTracerRegistered_ = false;
    }

    /// The slot at `top_` is read as "the frame the next acquire may reuse" and written as the
    /// sentinel that says there is nothing to reuse. Both need a Frame *object* there, not raw
    /// bytes: the pool owns the storage, and the sentinel is the frame that owns it until the
    /// next acquire constructs over it. Setting the frame's first slot through a
    /// `reinterpret_cast` to a Frame that was never constructed is what made UBSan read an invalid
    /// vptr at this line (CI run 41428440898: `FramePool::_resetTop` <- `acquire` <-
    /// `NodeVMSchedPass::apply`).
    inline void _placeSentinel() { new (top_) Frame(nullptr, nullptr, nullptr); }

    inline void _resetTop() { _placeSentinel(); }

    /// The name a log line prints for a frame's graph, from the frame's record (so these lines do
    /// not need `runtime/graph.h`).
    static const std::string &_layoutName(const camel::runtime::FrameLayout *layout) {
        static const std::string kNone{"(null)"};
        return layout != nullptr ? layout->name : kNone;
    }

    inline Frame *_acquire(const camel::runtime::FrameLayout *layout) {
        return acquireImpl<false>(layout, nullptr);
    }

    inline Frame *_acquire(const camel::runtime::FrameLayout *layout, ::Tuple *staticArea) {
        return acquireImpl<true>(layout, staticArea);
    }

    /// A frame is entered for a graph through the graph's record (camel/core/frame_layout.h):
    /// the caller passes `graph->frameLayout()`, which is the one thing this header needs from the
    /// graph, and the frame keeps that pointer for the call.
    template <bool MatchStaticArea>
    inline Frame *acquireImpl(const camel::runtime::FrameLayout *layout, ::Tuple *staticArea) {
        // The frame's graph record names the table its loop activities belong to. The pool's
        // context wrote that table here; a graph belongs to one context, so every pool of that
        // context writes the same pointer. A relaxed load sees it once published; only a different
        // table needs a release store, so the common per-frame acquisition does not write the
        // layout's cache line on every frame.
        if (layout != nullptr &&
            layout->activityTable.load(std::memory_order_relaxed) != activities_) {
            layout->activityTable.store(activities_, std::memory_order_release);
        }
        EXEC_WHEN_DEBUG({
            CAMEL_LOG_INFO_S(
                "FramePool",
                "[{}] Acquire request for runtime graph <{}>, top = {}, end = {}",
                mm::formatAddress(this, true),
                _layoutName(layout),
                mm::formatAddress(top_, true),
                mm::formatAddress(end_, true));
        });

        Frame *lastFrame = reinterpret_cast<Frame *>(top_);
        if (LIKELY(
                lastFrame->layout_ == layout &&
                (!MatchStaticArea || lastFrame->staticArea_ == staticArea))) {
#ifndef NDEBUG
            lastFrame->fillUninitializedSlotsForDebug();
#endif
            if (UNLIKELY(hasGcSlots(lastFrame))) {
                clearGcSlots(lastFrame);
            }
            if (holdsCounts_) {
                lastFrame->clearFrameOwnership();
                if (layout == nullptr || layout->hasCountedSlots) {
                    lastFrame->clearUnreturnedCopies();
                }
            }
            EXEC_WHEN_DEBUG({
                CAMEL_LOG_INFO_S(
                    "FramePool",
                    "[{}] Reusing existing frame of runtime graph <{}> at {}",
                    mm::formatAddress(this, true),
                    _layoutName(layout),
                    mm::formatAddress(lastFrame, true));
                frames_.push_back(lastFrame);
            });

            top_ = reinterpret_cast<std::byte *>(lastFrame->next_);
            return lastFrame;
        }

        GUARD(
            layout != nullptr && layout->finalized,
            std::format(
                "Runtime graph '{}' has no finalized frame layout.",
                layout != nullptr ? layout->name : "(null)"));
        const size_t frameSize = layout->frameSize;
        // Room for the frame and for the sentinel that _resetTop() writes after it.
        if (top_ + frameSize + sizeof(Frame) > end_) {
            throwFramePoolExhausted(layout, static_cast<size_t>(end_ - base_));
        }
        Frame *frame = new (top_) Frame(
            layout,
            MatchStaticArea ? staticArea : layout->staticArea,
            layout->runtimeDataType);
#ifndef NDEBUG
        frame->fillUninitializedSlotsForDebug();
#endif
        if (UNLIKELY(layout->runtimeDataType->refCount() != 0)) {
            clearGcSlots(frame);
        }
        frame->clearFrameOwnership();
        if (holdsCounts_ && layout->hasCountedSlots) {
            frame->markHoldsCounts();
            frame->clearUnreturnedCopies();
        }

        EXEC_WHEN_DEBUG({
            CAMEL_LOG_INFO_S(
                "FramePool",
                "[{}] Allocated new Frame for runtime graph <{}> at {}, size = {}",
                mm::formatAddress(this, true),
                _layoutName(layout),
                mm::formatAddress(frame, true),
                frameSize);
        });

        top_ += frameSize;

        EXEC_WHEN_DEBUG({ frames_.push_back(frame); });

        return frame;
    }

    inline Frame *acquire(const camel::runtime::FrameLayout *layout) {
        Frame *frame = _acquire(layout);
        frame->initializeLoopRounds();
        _resetTop();
        return frame;
    }

    inline Frame *acquire(const camel::runtime::FrameLayout *layout, ::Tuple *staticArea) {
        Frame *frame = _acquire(layout, staticArea);
        frame->initializeLoopRounds();
        _resetTop();
        return frame;
    }

    /// Releases every frame from the pool's top down to `frame`, inclusive. A frame the pool does
    /// not hold is left alone. This is the way out for an activation unwound by a C++ exception,
    /// where no return gave its frames back: `release` only takes the top frame, and releasing the
    /// root alone would pass over the frames above it. When `releaseFrame` is false the frames
    /// above `frame` go and `frame` stays (a borrowed root).
    inline void releaseTo(Frame *frame, bool releaseFrame = true) {
        if (frame == nullptr || !isActive(frame)) {
            return;
        }
        std::vector<Frame *> active;
        forEachActiveFrame([&](Frame *one) { active.push_back(one); });
        for (auto it = active.rbegin(); it != active.rend(); ++it) {
            Frame *one = *it;
            if (one == frame) {
                if (releaseFrame) {
                    one->releaseHeldCounts();
                    release(one);
                }
                break;
            }
            if (!isActive(one)) {
                continue;
            }
            one->releaseHeldCounts();
            release(one);
        }
    }

    inline void release(Frame *frame) {
        EXEC_WHEN_DEBUG({
            CAMEL_LOG_INFO_S(
                "FramePool",
                "[{}] Releasing frame of graph <{}> at {}",
                mm::formatAddress(this, true),
                _layoutName(frame->layout_),
                mm::formatAddress(frame, true));
            GUARD(
                reinterpret_cast<std::byte *>(frame) < top_,
                "Trying to release a frame that is already released.");
            Frame *last = frames_.back();
            GUARD(
                last == frame,
                std::format(
                    "Trying to release a frame that is not on top, top frame of graph <{}> is at "
                    "{}.",
                    _layoutName(last->layout_),
                    mm::formatAddress(last, true)));
        });

        // Whatever loops this frame left open go with it, whether they reached their end or a fault
        // abandoned them: the next activation the frame is handed to starts with none
        // (camel/core/context/frame_activities.h).
        FrameActivities::releaseAll(frame);
        frame->clearFaultState();
        frame->next_ = reinterpret_cast<Frame *>(top_);
        top_         = reinterpret_cast<std::byte *>(frame);

        EXEC_WHEN_DEBUG({
            frames_.pop_back();
            CAMEL_LOG_INFO_S(
                "FramePool",
                "[{}] Frame released. New top = {}",
                mm::formatAddress(this, true),
                mm::formatAddress(top_, true));
        });
    }

    void *topAddr() { return &top_; }

    /// Whether the memory `frame` stands in is this pool's arena. A frame the pool gave back is
    /// still inside the arena, so this answers where the storage came from, which is the question
    /// a caller that may not keep a pool frame asks: a released frame's storage is the next
    /// acquire's.
    bool owns(const Frame *frame) const {
        auto *address = reinterpret_cast<const std::byte *>(frame);
        return address >= base_ && address < end_;
    }

    // A frame's own facts, read by every store that holds frames: what it keeps alive, whether its
    // dynamic area holds a managed reference, and the clearing of those slots when a frame starts.
    // The pool was the first store and `ActiveFrameStore` below is the second; a second copy of
    // these three would be a second answer to "what does a frame hold".
    //
    // Frame reuse must clear stale managed references, but scalar-only frames dominate FVM hot
    // paths such as recursive fib. Test the precomputed ref count before entering the clearing
    // loop so GC safety stays tied to the layout while pure-scalar frames stay cheap.
    static bool hasGcSlots(const Frame *frame) {
        const type::TupleType *layout = frame->dynamicAreaType_;
        return layout && layout->refCount() != 0;
    }

    static void clearGcSlots(Frame *frame) {
        GUARD(frame != nullptr, "Cannot clear a null frame.");
        const type::TupleType *layout = frame->dynamicAreaType_;
        if (!layout || layout->refCount() == 0) {
            return;
        }
        const size_t *refs = layout->refs();
        for (size_t i = 0; i < layout->refCount(); ++i) {
            frame->dynamicArea_[refs[i]] = NullSlot;
        }
    }

    static void traceFrame(
        Frame *frame, const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
        // The graph being run stays: its version may be held by no program any more. The frame
        // reaches it through its record and marks it as it goes (runtime/graph.cpp,
        // `markFrameGraph`, the one place that needs the graph's definition for the cast to its
        // object base). The
        // record's own pointer back to the graph is the record's to keep current, so nothing here
        // writes to the record.
        if (frame->layout_ != nullptr) {
            markFrameGraph(frame, relocate);
        }
        if (frame->staticArea_ && frame->staticDataLayout()) {
            frame->staticArea_->updateRefs(relocate, frame->staticDataLayout());
        }
        if (frame->dynamicAreaType_) {
            frame->updateRefs(relocate, nullptr);
        }
    }

    /// Whether this pool handed `frame` out and has not taken it back: the storage is the pool's
    /// own arena and the frame sits below its top. A frame another store laid out is not this
    /// pool's, however its address compares with `top_` -- `ActiveFrameStore` takes its frames from
    /// the heap and frees them itself -- and answering by the address alone called such a frame
    /// live, so a caller that asks before releasing handed it to `release`, whose stack order it
    /// does not follow. The reference executor states the invariant where it keeps a suspended
    /// walk's frame: a paused producer may not stand in a pool frame, because the pool is last in,
    /// first out, and the frames opened after the walk are given back while it is still open. This
    /// is that invariant on the pool's own side.
    inline bool isActive(Frame *frame) const {
        if (!owns(frame))
            return false;
        return reinterpret_cast<const std::byte *>(frame) < top_;
    }

    void foreach (const std::function<void(Frame *)> &fn) const {
        forEachActiveFrame([&](Frame *frame) { fn(frame); });
    }

    /// The frames one activation unwinds: those at and above `first`, the frame it started at. The
    /// frames below `first` belong to activations that go on running when the fault is caught, and
    /// what they hold is theirs. `first` is the activation's root frame when the pool holds it and
    /// the activation owns it; for an activation whose root is borrowed or kept by a store it is
    /// the position `mark` gave when the activation entered (the frames above it are the ones it
    /// opened), and the borrowed root or the stored root itself is the lender's or the store's.
    void foreachUnwinding(Frame *first, const std::function<void(Frame *)> &fn) const {
        if (first == nullptr) {
            return;
        }
        auto *from = reinterpret_cast<std::byte *>(first);
        if (from < base_ || from > top_) {
            return;
        }
        for (std::byte *cursor = base_; cursor < top_;) {
            Frame *frame = reinterpret_cast<Frame *>(cursor);
            if (!frame->layout_ || !frame->dynamicAreaType_) {
                break;
            }
            if (cursor >= from) {
                fn(frame);
                // The rows for the loops that were open have run above (they read the values
                // out of the frame); what the frame still holds is a reference whose last-use
                // row the fault kept from running. Give it back after the rows, once.
                frame->releaseHeldCounts();
            }
            cursor += frame->layout_->frameSize;
        }
    }

    /// The position of the first frame a frame acquired now would take: the pool's top. An
    /// activation saved it before it ran, so that what it opens is exactly what is at and above
    /// this position when its fault is handled.
    Frame *mark() const { return reinterpret_cast<Frame *>(top_); }

    /// Releases the frames an activation unwinds, from the top down: those at and above `first`
    /// (`foreachUnwinding`). `first` is the activation's root frame when the pool holds it and
    /// the activation owns it, or the position `mark` gave at entry otherwise -- the frames above
    /// a borrowed or stored root are the ones the activation opened, and they go back here once
    /// the fault has been given back. Defined out of line (runtime/exec_plan_store.cpp): the walk
    /// and the list it fills would otherwise sit in the native frame of every activation that can
    /// be in the middle of a fault, and a recursive interpreter keeps one such frame per level.
    void releaseFrom(Frame *first);

  private:

    template <typename Visitor> void forEachActiveFrame(Visitor &&visitor) const {
        for (std::byte *cursor = base_; cursor < top_;) {
            Frame *frame = reinterpret_cast<Frame *>(cursor);
            if (!frame->layout_ || !frame->dynamicAreaType_) {
                break;
            }
            visitor(frame);
            cursor += frame->layout_->frameSize;
        }
    }

    void traceActiveFrames(
        const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) const {
        forEachActiveFrame([&](Frame *frame) { traceFrame(frame, relocate); });
    }

    /// Marks the graph an active frame runs, so a collection keeps it. Out of line in
    /// runtime/graph.cpp: passing the graph to the collector needs its definition (it is an
    /// `rtdata::Object`), which this header deliberately does not have. One call per active frame
    /// per collection.
    static void markFrameGraph(
        Frame *frame, const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate);

    std::byte *base_;
    std::byte *top_;
    std::byte *end_;
    camel::core::context::FrameActivities *activities_ = nullptr;
    bool holdsCounts_        = false;
    bool gcTracerRegistered_ = false;
    std::vector<Frame *> frames_;
};

/// The frames of activations that can be suspended and resumed -- a producer that stops where it
/// hands an element out and goes on at the next pull.
///
/// `FramePool` cannot hold these: it is a stack allocator, a frame is released in the reverse of
/// the order it was acquired, every live frame sits below the pool's top, and the collector reads
/// the arena between those two ends. A suspended producer is not like that -- the frames opened
/// after it are released before it runs again -- so it gets a frame of its own here: allocated one
/// at a time, freed one at a time, and it holds the values the suspended walk computed before it
/// stopped.
///
/// The collector finds those values because this store is an external root: registered, its tracer
/// reads every frame it holds, and a frame's own roots are `FramePool::traceFrame` -- the same
/// statement the pool's frames are read by, so the two cannot drift apart. What the store belongs
/// to is the suspended activation (a `Stream`, or the activation object the stream runtime keeps),
/// not the call that started it: the frame goes with the walk that stopped.
///
/// The allocation and the tracing are here together and nothing else is, so that the suspended walk
/// of the stream runtime needs no second frame kind.
///
/// `holdsCounts` says whether the frames of this store hold the producer references the plan's
/// count gives back at each value's last use, the same choice a `FramePool` makes for its frames.
class ActiveFrameStore {
  public:
    /// `activities` is the table of the context whose pass owns this store; every frame acquired
    /// here reaches that context's table through its graph record. Null keeps the frames of no
    /// context, which no loop may open an activity on.
    explicit ActiveFrameStore(
        bool holdsCounts = false, camel::core::context::FrameActivities *activities = nullptr)
        : activities_(activities), holdsCounts_(holdsCounts) {}
    ActiveFrameStore(const ActiveFrameStore &)            = delete;
    ActiveFrameStore &operator=(const ActiveFrameStore &) = delete;
    ~ActiveFrameStore() {
        unregisterGcTracer();
        // A frame still here when the store goes belongs to an activation that ended. When its
        // activity recorded a normal end, the slots the plan keeps for the program were transferred
        // and are left alone; otherwise the activation was abandoned and every held slot comes
        // back. The store is the only thing that can free the frame.
        for (Frame *frame : frames_) {
            camel::core::context::FrameActivities::releaseAll(frame);
            frame->releaseHeldCounts(normalEnd_);
            frame->~Frame();
            std::free(frame);
        }
        frames_.clear();
    }

    /// Records that the activity this store belongs to reached its own end, including a join
    /// handover. The destructor then leaves the kept slots transferred; without this call the
    /// activation is treated as abandoned and every held slot is given back.
    void markNormalEnd() noexcept { normalEnd_ = true; }

    /// Registers this store as a root of the collector. A store that holds frames without being
    /// registered holds them where the collector cannot see them, so the two are always done
    /// together.
    void registerGcTracer() {
        if (gcTracerRegistered_) {
            return;
        }
        camel::core::mm::autoSpace().registerExternalRootTracer(
            this,
            "ActiveFrameStore.suspendedFrames",
            [this](const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
                traceActiveFrames(relocate);
            });
        gcTracerRegistered_ = true;
    }

    void unregisterGcTracer() {
        if (!gcTracerRegistered_) {
            return;
        }
        camel::core::mm::autoSpace().unregisterExternalRootTracer(this);
        gcTracerRegistered_ = false;
    }

    /// A frame for an activation that may suspend, laid out by the graph it runs: the layout is the
    /// graph's record (camel/core/frame_layout.h), as it is for the pool's frames.
    inline Frame *acquire(const camel::runtime::FrameLayout *layout) {
        GUARD(
            layout != nullptr && layout->finalized,
            std::format(
                "A suspended activation asked for a frame of a runtime graph whose layout is not "
                "finalized: '{}'",
                layout != nullptr ? layout->name : "(null)"));
        layout->activityTable.store(activities_, std::memory_order_release);
        auto *storage = static_cast<std::byte *>(std::malloc(layout->frameSize));
        if (storage == nullptr) {
            throw std::bad_alloc();
        }
        Frame *frame = new (storage) Frame(layout, layout->staticArea, layout->runtimeDataType);
#ifndef NDEBUG
        frame->fillUninitializedSlotsForDebug();
#endif
        if (UNLIKELY(FramePool::hasGcSlots(frame))) {
            FramePool::clearGcSlots(frame);
        }
        frame->clearFrameOwnership();
        if (holdsCounts_ && layout->hasCountedSlots) {
            frame->markHoldsCounts();
            frame->clearUnreturnedCopies();
        }
        frame->initializeLoopRounds();
        frames_.push_back(frame);
        return frame;
    }

    /// The bytes a frame occupies: the header every frame has, one slot word per storage slot
    /// (`Frame::storageSlotsFor`, so slot 0 is always present), the four-byte unreturned-copy
    /// count per storage slot after them, the borrowed-reference flags and loop-owned state bases
    /// when the graph's plan needs them, the fault-state tail word, the whole rounded to the
    /// frame's alignment. `Frame::frameTailBytes` is the one expression for everything after the
    /// header; every other answer is this one: `GCGraph::frameSize()` (kernel/runtime/graph.cpp)
    /// and `GraphDraft::frameSize()` (kernel/runtime/draft.h) call it with the slot count of their
    /// own table, so there is no second writing of the formula to drift from this one. A frame
    /// reaches the layout through `runtimeDataLayout()`, which is that same tuple type -- so the
    /// count a copy steps by is the frame's own number of slots, not a bound on it.
    static constexpr size_t
    frameBytesOf(size_t slots, bool borrowedFlags = false, uint32_t loopOwnedSlots = 0) {
        constexpr size_t alignment = alignof(Frame);
        const size_t storage       = Frame::storageSlotsFor(slots);
        const size_t bytes =
            sizeof(Frame) + Frame::frameTailBytes(storage, borrowedFlags, loopOwnedSlots);
        return (bytes + alignment - 1) & ~(alignment - 1);
    }

    /// The same number for a final layout: the layout's runtime data tuple is the frame's slot
    /// table, and its plan-sized ownership fields say whether the frame has the borrowed flags
    /// and how many loop-owned state bases it carries.
    static size_t frameBytesOf(const camel::runtime::FrameLayout *layout) {
        GUARD(
            layout != nullptr && layout->runtimeDataType != nullptr,
            "Asking for the bytes of a frame whose layout is not final.");
        return frameBytesOf(
            layout->runtimeDataType->size(),
            layout->loopBorrowedFlags,
            layout->loopOwnedSlots);
    }

    /// Takes a frame out of the pool an activation ran in and into this store: what a walk that
    /// stopped short holds is the walk's, and the values it computed before it stopped come with
    /// it, slot for slot. This copies; giving the pool's frame back stays its holder's business.
    inline Frame *adopt(Frame *source) {
        GUARD(
            source != nullptr && source->frameLayout() != nullptr,
            "Adopting a frame that has no layout: a suspended walk holds no such frame.");
        // The copy is `slotBase()` to `slotBase()` for the layout's slot count, and the layout's
        // byte size is `frameBytesOf` of that same count (the one place the formula is written),
        // so the copy and the frame it lands in are one number measured twice, not two numbers to
        // compare here.
        Frame *frame           = acquire(source->frameLayout());
        const size_t slotCount = source->runtimeDataLayout()->size();
        std::memcpy(frame->slotBase(), source->slotBase(), slotCount * sizeof(slot_t));
        frame->copyFaultStateFrom(*source);
        if (holdsCounts_ && source->holdsCounts()) {
            frame->copyUnreturnedCopiesFrom(*source);
            frame->copyFrameOwnershipFrom(*source);
        } else {
            frame->clearUnreturnedCopies();
            frame->clearFrameOwnership();
        }
        return frame;
    }

    /// Gives back a frame `acquire` made, and whatever it held. One frame at a time: the pool's
    /// order is not this store's. `normalEnd` says the activation reached its own end; the default
    /// abandons it and gives every held slot back.
    inline void release(Frame *frame, bool normalEnd = false) {
        const auto found = std::find(frames_.begin(), frames_.end(), frame);
        GUARD(
            found != frames_.end(),
            "Releasing a suspended-activation frame this store does not hold.");
        frames_.erase(found);
        camel::core::context::FrameActivities::releaseAll(frame);
        frame->releaseHeldCounts(normalEnd);
        frame->~Frame();
        std::free(frame);
    }

    size_t size() const { return frames_.size(); }

    bool empty() const { return frames_.empty(); }

  private:
    void traceActiveFrames(
        const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) const {
        for (Frame *frame : frames_) {
            FramePool::traceFrame(frame, relocate);
        }
    }

    std::vector<Frame *> frames_;
    camel::core::context::FrameActivities *activities_ = nullptr;
    bool holdsCounts_        = false;
    bool normalEnd_          = false;
    bool gcTracerRegistered_ = false;
};

class FrameArgsView : public ArgsView {
  private:
    Frame &frame_;
    const data_arr_t &indices_;

  public:
    FrameArgsView(Frame &frame, const data_arr_t &indices) : frame_(frame), indices_(indices) {}

    size_t size() const override { return indices_.size(); }

    slot_t slot(size_t index) const override {
        GUARD(index < indices_.size(), "ArgsView index out of range");
        data_idx_t dataIdx = indices_[index];
        return frame_.get<slot_t>(dataIdx);
    }

    void setSlot(size_t index, slot_t value) override {
        GUARD(index < indices_.size(), "ArgsView index out of range");
        data_idx_t dataIdx = indices_[index];
        frame_.set(dataIdx, value);
    }

    type::TypeCode code(size_t index) const override {
        GUARD(index < indices_.size(), "ArgsView index out of range");
        data_idx_t dataIdx = indices_[index];
        return frame_.codeAt(dataIdx);
    }

    type::Type *type(size_t index) const override {
        GUARD(index < indices_.size(), "ArgsView index out of range");
        data_idx_t dataIdx = indices_[index];
        return frame_.typeAt<type::Type>(dataIdx);
    }
};

/**
 * ArgsView backed by slot_t*. Used by JIT call sites to build OPER arguments on the C++ stack
 */
class SlotArgsView : public ArgsView {
  private:
    slot_t *slots_;
    ::Tuple *staticArea_;
    const type::TupleType *runtimeDataType_;
    const type::TupleType *staticDataType_;
    const data_arr_t &indices_;

  public:
    SlotArgsView(
        slot_t *slots, ::Tuple *staticArea, const type::TupleType *runtimeDataType,
        const type::TupleType *staticDataType, const data_arr_t &indices)
        : slots_(slots), staticArea_(staticArea), runtimeDataType_(runtimeDataType),
          staticDataType_(staticDataType), indices_(indices) {}

    size_t size() const override { return indices_.size(); }

    slot_t slot(size_t index) const override {
        GUARD(index < indices_.size(), "ArgsView index out of range");
        data_idx_t dataIdx = indices_[index];
        if (dataIdx > 0)
            return slots_[dataIdx];
        return staticArea_->get<slot_t>(static_cast<size_t>(-dataIdx));
    }

    void setSlot(size_t index, slot_t value) override {
        GUARD(index < indices_.size(), "ArgsView index out of range");
        data_idx_t dataIdx = indices_[index];
        if (dataIdx > 0)
            slots_[dataIdx] = value;
        else
            staticArea_->set<slot_t>(static_cast<size_t>(-dataIdx), value, staticDataType_);
    }

    type::TypeCode code(size_t index) const override {
        GUARD(index < indices_.size(), "ArgsView index out of range");
        data_idx_t dataIdx = indices_[index];
        if (dataIdx > 0)
            return runtimeDataType_->codeAt(static_cast<size_t>(dataIdx));
        return staticDataType_->codeAt(static_cast<size_t>(-dataIdx));
    }

    type::Type *type(size_t index) const override {
        GUARD(index < indices_.size(), "ArgsView index out of range");
        data_idx_t dataIdx = indices_[index];
        if (dataIdx > 0)
            return runtimeDataType_->typeAt(static_cast<size_t>(dataIdx));
        return staticDataType_->typeAt(static_cast<size_t>(-dataIdx));
    }
};

} // namespace camel::core::context
