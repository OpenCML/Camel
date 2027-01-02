// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The executor's reading of the slot rows (camel/runtime/exec_plan.h, `SlotRow`;
 * docs/internals/slot-ownership.cn.md). One walk: the rows of one segment of the table, in the
 * order the segment holds them, on the frame a back end is running.
 *
 * Every counted frame slot owns one reference. A row copies (the target takes a reference of its
 * own, the source keeps its), moves (the target takes the source's, the source slot is empty) or
 * drops (the source's reference comes back, the slot is empty) it; a `Unpack` or `Spread` is one
 * whole action over a container. A value the count does not own travels as a `Word`: the target
 * takes the word the source holds, nothing is counted and the source keeps it. The row's kind is
 * the executor's only instruction: it never asks whether a value is counted to decide how to carry
 * it. The holders outside the frame's slot table are a constant of the graph, a capture the frame
 * reads, a callee's formal, an operator's operand (the value an in-place form hands over), the
 * graph's result, and a member or element of a container the node at the row's position made.
 *
 * A `Make` row and a `Read` row are not actions: the node's instruction makes the value in its
 * slot, and a read takes no count. The walk skips both; the check is what holds the frame to them.
 */

#include "camel/runtime/exec_plan.h"
#include "camel/runtime/formal_slot.h"

#include "camel/core/context/frame.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/loop_driver.h"
#include "camel/execute/observer.h"
#include "camel/execute/slot_presence.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph.h"

#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace camel::runtime {
namespace {

using ::Array;
using ::Function;
using ::Struct;
using ::Tuple;
using camel::core::context::Frame;
using camel::core::rtdata::Object;
using camel::core::type::ArrayType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

using Holder = ExecPlan::SlotHolderKind;
using Kind   = ExecPlan::SlotRowKind;
using Ref    = ExecPlan::SlotRef;
using Row    = ExecPlan::SlotRow;

/// A row the executor cannot carry out: a table the plan side wrote wrong, not a user's program.
/// The family name is the plan's (`slot-row-exec-*`), and the detail says which row and why.
[[noreturn]] void refuseRow(std::string_view name, std::string_view detail) {
    throw std::logic_error(std::format("slot-row-exec-{}: {}", name, detail));
}

/// A data slot of the frame: 1 .. `layout->size() - 1`. Index zero is not a slot.
bool frameSlotOf(const Frame *frame, gc_data_idx_t slot) {
    if (slot <= 0) {
        return false;
    }
    const TupleType *layout = frame->runtimeDataLayout();
    return layout != nullptr && static_cast<size_t>(slot) < layout->size();
}

const Type *slotTypeOf(Frame *frame, gc_data_idx_t slot) {
    return frame->typeAt<Type>(static_cast<data_idx_t>(slot));
}

/// A counted value's last use gives its frame slot back: tell the observer before the row empties
/// the slot, so a name that has run still says where it was last used without keeping the value.
/// A slot that holds no value has no last use to report.
void announceSlotReturned(Frame *frame, gc_data_idx_t slot, gc_node_ref_t useNode) {
    if (frame == nullptr || !frame->holdsCounts()) {
        return;
    }
    const Type *type   = slotTypeOf(frame, slot);
    const slot_t value = frame->get<slot_t>(static_cast<data_idx_t>(slot));
    if (!isCountedType(type) || value == NullSlot || value == ::DeadSlot ||
        value == camel::core::mm::kDebugUninitializedSlot) {
        return;
    }
    if (camel::execute::ExecutionObserver *observer = camel::execute::executionObserver()) {
        observer->slotReturned(frame, slot, useNode);
    }
}

/// The count a row applies is the frame's own mode: a frame that holds counts counts every traced
/// value, one that does not counts the values it counted before (a `Ref` box, a counted `Foreign`).
void retainValue(Frame *frame, Object *object) {
    if (object == nullptr) {
        return;
    }
    if (frame->holdsCounts()) {
        camel::core::rtdata::retainTracedCount(object);
    } else {
        camel::core::rtdata::retainCountNow(object);
    }
}

void giveBackValue(Frame *frame, Object *object) {
    if (object == nullptr) {
        return;
    }
    if (frame->holdsCounts()) {
        camel::core::rtdata::giveBackTracedCount(object);
    } else {
        camel::core::rtdata::giveBackCountNow(object);
    }
}

/// One value a row reads: the slot itself, what is behind it, and whether the value is counted.
struct Source {
    slot_t value       = NullSlot;
    Object *object     = nullptr;
    const Type *type   = nullptr;
    bool counted       = false;
    bool inFrame       = false; // the reference is a frame slot's (the frame owns it)
    gc_data_idx_t slot = 0;     // where that reference sits, when inFrame
};

/// The value a source holder names. A frame slot is read as it stands; a constant from the
/// graph's constant pool; a capture from the frame's slot or static area at the index the row
/// carries (the value a region's frame copied in from the frame outside it).
Source readSource(const ExecPlan &plan, Frame *frame, const Ref &ref, uint32_t position) {
    Source source;
    switch (ref.kind) {
    case Holder::FrameSlot: {
        const gc_data_idx_t slot = static_cast<gc_data_idx_t>(ref.index);
        if (!frameSlotOf(frame, slot)) {
            refuseRow(
                "slot",
                std::format("a row reads frame slot {} outside the frame's slots", ref.index));
        }
        source.type    = slotTypeOf(frame, slot);
        source.value   = frame->get<slot_t>(static_cast<data_idx_t>(slot));
        source.counted = isCountedType(source.type);
        source.inFrame = true;
        source.slot    = slot;
        break;
    }
    case Holder::Constant: {
        const GCGraph *graph = frame->graph();
        const GCNode *node =
            graph != nullptr && ref.index < graph->nodeCount() ? graph->node(ref.index) : nullptr;
        if (node == nullptr || graph->view().kindOf(ref.index) != camel::graph::NodeKind::Data) {
            refuseRow(
                "constant",
                std::format("a row reads node {} as a constant, and it is not one", ref.index));
        }
        const std::optional<slot_t> value = graph->view().constantOf(ref.index);
        if (!value.has_value()) {
            refuseRow("constant", std::format("node {} names no constant", ref.index));
        }
        source.value   = *value;
        source.type    = node->dataType();
        source.counted = isCountedType(source.type);
        break;
    }
    case Holder::Capture: {
        const data_idx_t index = static_cast<data_idx_t>(static_cast<int32_t>(ref.index));
        if (index == 0 || (index > 0 && !frameSlotOf(frame, static_cast<gc_data_idx_t>(index)))) {
            refuseRow(
                "capture",
                std::format("a row reads capture {} outside the frame", ref.index));
        }
        source.type    = frame->typeAt<Type>(index);
        source.value   = frame->get<slot_t>(index);
        source.counted = isCountedType(source.type);
        source.inFrame = index > 0;
        source.slot    = index > 0 ? static_cast<gc_data_idx_t>(index) : 0;
        break;
    }
    default:
        refuseRow(
            "source",
            std::format("holder kind {} is not a source a row reads", static_cast<int>(ref.kind)));
    }
    // A frame slot the row reads is full: the table's guarantee, and a slot that holds no value
    // is a gap of the table, not a value the run may carry on with.
    if (source.inFrame && source.slot > 0 && slotHoldsNoValue(source.type, source.value)) {
        const GCGraph *graph = frame->graph();
        if (graph != nullptr) {
            const gc_node_ref_t node =
                position < plan.topo.size() ? plan.topo[position] : kInvalidNodeRef;
            refuseEmptySlot(*graph, node, source.slot, position);
        }
    }
    source.object = camel::core::rtdata::fromSlot<Object *>(source.value);
    return source;
}

/// The data slot of the value an `Aggregate` member is written into: the value the node at the
/// row's position makes, or -- at a repetition's own rows -- the repetition's tuple. A repetition's
/// scope is past the arms: `1 + arms + 3 * loop + moment`, the moment 0 the entry, 1 the round and
/// 2 the exit. Its own rows stand at its first position (the entry rows) and at its own position
/// (the round and the exit rows); a node row inside the repetition reads the value the node makes.
/// A delivering repetition keeps its state (the tuple the entry rows fill) in the round's value
/// slot while its rounds run.
gc_data_idx_t containerSlotOf(const ExecPlan &plan, uint32_t position, uint32_t scope) {
    const uint32_t armCount = static_cast<uint32_t>(plan.branchArmEntries.size());
    if (scope > armCount) {
        const uint32_t past   = scope - 1 - armCount;
        const uint32_t index  = past / 3;
        const uint32_t moment = past % 3;
        if (index < plan.loops.size()) {
            const ExecLoop &loop = plan.loops[index];
            if ((moment == 0 && position == loop.begin) ||
                (moment != 0 && position == loop.position)) {
                // A loop whose state is its components keeps its value tuple in its own slot and
                // hands that tuple out a round, so the loop's own rows write its members when it
                // stands for the round or the exit. A loop whose state is a tuple the rounds fill
                // keeps that tuple in the round's value slot; its value tuple (the state and the
                // collection arrays) is the loop's own slot, written on the path that leaves.
                if (loop.stateComponents) {
                    return loop.stateSlot;
                }
                if (moment != 2 && loop.delivers && loop.roundValueSlot != 0) {
                    return loop.roundValueSlot;
                }
                return loop.stateSlot;
            }
        }
    }
    if (position >= plan.topo.size()) {
        return 0;
    }
    const gc_node_ref_t node = plan.topo[position];
    if (node >= plan.dataIndexByRef.size()) {
        return 0;
    }
    return plan.dataIndexByRef[node];
}

/// One row on one frame: the source is read once, the target takes the reference or a copy of it.
class RowRunner {
  public:
    RowRunner(const ExecPlan &plan, Frame *frame, uint32_t position, uint32_t scope)
        : plan_(plan), frame_(frame), position_(position), scope_(scope) {
        // The tapes whose rounds keep only the last entry: the driver's `takeLoopRound` fills the
        // one cell the tape starts with and writes it again every round after, so the tape never
        // grows. A repetition whose rounds run through the rows gives the same treatment to an
        // install into that tape's element: the first round fills the cell, every round after it
        // writes the cell it already has.
        for (size_t li = 0; li < plan.loops.size(); ++li) {
            const ExecLoop &loop = plan.loops[li];
            if (loop.guard || loop.terminalRecord || loop.collectionCount == 0 ||
                loop.collectionCount > camel::runtime::LoopLayout::kMarkedCollections) {
                continue;
            }
            const uint64_t marks = loop.layout.lastOnlyCollections;
            if (marks == 0) {
                continue;
            }
            for (size_t c = 0; c < loop.collectionCount; ++c) {
                if (((marks >> c) & 1u) == 0) {
                    continue;
                }
                const gc_data_idx_t slot = c < loop.collectionSlotList.size()
                                               ? loop.collectionSlotList[c]
                                               : (loop.collectionCount == 1 ? loop.stateSlot : 0);
                if (slot > 0) {
                    lastOnlyTapes_.push_back(LastOnlyTape{slot, loop.begin, loop.position});
                }
            }
        }
        // The value of a by-position EACH is written at each round's own place: the rows install
        // the round's result into the array the repetition started with the rounds' count, so an
        // install into that array's element takes the round the frame holds. A parallel back end
        // hands that array to the ranges of rounds, each writing its positions; an append would
        // order the value by the rounds' finishing instead.
        for (size_t li = 0; li < plan.loops.size(); ++li) {
            const ExecLoop &loop = plan.loops[li];
            if (loop.guard || loop.terminalRecord || loop.delivers || loop.handsOutARun ||
                loop.join != camel::runtime::ExecLoop::Join::Position ||
                loop.cursorSlot != UINT32_MAX || loop.stateSlot <= 0 || loop.roundSlot <= 0) {
                continue;
            }
            positionTapes_.push_back(PositionTape{loop.stateSlot, loop.roundSlot});
        }
    }

    void run(const Row &row) {
        switch (row.kind) {
        case Kind::Make:
        case Kind::Read:
            return;
        case Kind::Copy:
            copyAcross(row);
            return;
        case Kind::Move:
            moveAcross(row);
            return;
        case Kind::Word:
            wordAcross(row);
            return;
        case Kind::Drop:
            drop(row);
            return;
        case Kind::Unpack:
            unpack(row);
            return;
        case Kind::Spread:
            spread(row);
            return;
        default:
            refuseRow(
                "kind",
                std::format("row kind {} is not an action", static_cast<int>(row.kind)));
        }
    }

    /// A `Copy`/`Move`/`Word` row aimed at a callee's formal runs at the call boundary
    /// (`applySlotRowsBeforeCall`), never here.
    static bool isCallRow(const Row &row) {
        return (row.kind == Kind::Copy || row.kind == Kind::Move || row.kind == Kind::Word) &&
               row.to.kind == Holder::CalleeFormal;
    }

  private:
    void copyAcross(const Row &row) {
        if (isCallRow(row)) {
            return;
        }
        const Source source = readSource(plan_, frame_, row.from, position_);
        install(row.to, source, /*moving=*/false);
    }

    void moveAcross(const Row &row) {
        if (isCallRow(row)) {
            return;
        }
        const Source source = readSource(plan_, frame_, row.from, position_);
        // A Move out of the frame into a callee, a container or an in-place operand hands the
        // slot's reference over: the source slot is emptied here, its value's last use.
        if (source.inFrame && row.to.kind != Holder::FrameSlot) {
            announceSlotReturned(
                frame_,
                source.slot,
                position_ < plan_.topo.size() ? plan_.topo[position_]
                                              : camel::runtime::kInvalidNodeRef);
        }
        install(row.to, source, /*moving=*/true);
    }

    /// A plain value's word: the target takes the word the source holds as it stands.
    /// No reference is counted, and the source slot keeps its word. The holders are the ones a
    /// reference install has, except an in-place operator's operand (the operator reads the word
    /// where it is). A callee's formal and the graph's result run at their boundaries.
    void wordAcross(const Row &row) {
        if (isCallRow(row)) {
            return;
        }
        const Source source = readSource(plan_, frame_, row.from, position_);
        switch (row.to.kind) {
        case Holder::FrameSlot: {
            const gc_data_idx_t slot = static_cast<gc_data_idx_t>(row.to.index);
            if (!frameSlotOf(frame_, slot)) {
                refuseRow(
                    "slot",
                    std::format(
                        "a row writes frame slot {} outside the frame's slots",
                        row.to.index));
            }
            frame_->set(static_cast<data_idx_t>(slot), source.value);
            return;
        }
        case Holder::Aggregate:
            installMember(row.to, source, /*moving=*/false);
            return;
        case Holder::Element:
            installElement(row.to, source, /*moving=*/false);
            return;
        case Holder::Return:
            refuseRow("return", "a Word row answers the graph's result at its end, not here");
        case Holder::Operator:
            refuseRow(
                "operator",
                std::format(
                    "a Word row names the operand of node {}; a plain word is read where it is",
                    row.to.index));
        default:
            refuseRow(
                "target",
                std::format(
                    "holder kind {} is not a target a Word row writes",
                    static_cast<int>(row.to.kind)));
        }
    }

    /// Installs `source` in `to`. A Copy takes a reference of its own (the container or the frame
    /// takes it; the source keeps its own). A Move hands the source slot's reference to the target:
    /// a frame slot takes the word through `moveSlot`, a container takes its own reference and the
    /// source slot's comes back through `releaseSlot`. Nothing is counted for the Move itself.
    void install(const Ref &to, const Source &source, bool moving) {
        switch (to.kind) {
        case Holder::FrameSlot: {
            const gc_data_idx_t slot = static_cast<gc_data_idx_t>(to.index);
            if (!frameSlotOf(frame_, slot)) {
                refuseRow(
                    "slot",
                    std::format("a row writes frame slot {} outside the frame's slots", to.index));
            }
            if (moving) {
                if (!source.inFrame) {
                    refuseRow("source", "a Move writes a constant or a capture into a frame slot");
                }
                frame_->moveSlot(
                    static_cast<data_idx_t>(source.slot),
                    static_cast<data_idx_t>(slot));
            } else {
                // A Copy of the value the slot already holds asks for no second reference: the
                // slot's own reference is the one the copy names. The slot's write settles only a
                // value it replaces, so a retain here would add a holder nothing gives back.
                if (source.counted &&
                    frame_->get<slot_t>(static_cast<data_idx_t>(slot)) != source.value) {
                    retainValue(frame_, source.object);
                }
                frame_->set(static_cast<data_idx_t>(slot), source.value);
            }
            return;
        }
        case Holder::Aggregate:
            installMember(to, source, moving);
            return;
        case Holder::Element:
            installElement(to, source, moving);
            return;
        case Holder::Operator:
            installOperator(to, source, moving);
            return;
        case Holder::CalleeFormal:
            refuseRow("callee", "a CalleeFormal row runs outside a call");
        case Holder::Return:
            refuseRow("return", "a Return row runs outside the graph's end");
        default:
            refuseRow(
                "target",
                std::format(
                    "holder kind {} is not a target a row writes",
                    static_cast<int>(to.kind)));
        }
    }

    /// A member of the value the node at the row's position made (a Bind's tuple, a loop's state
    /// tuple). The container takes a reference for the member; a Move then gives the source's
    /// reference back, so the member holds the one the source slot held.
    void installMember(const Ref &to, const Source &source, bool moving) {
        const gc_data_idx_t container = containerSlotOf(plan_, position_, scope_);
        if (container == 0) {
            refuseRow("aggregate", "a row writes a member of a value the position has no node for");
        }
        const Type *ctype           = slotTypeOf(frame_, container);
        const slot_t containerValue = frame_->get<slot_t>(static_cast<data_idx_t>(container));
        if (ctype != nullptr && ctype->code() == TypeCode::Tuple) {
            auto *tuple = camel::core::rtdata::fromSlot<Tuple *>(containerValue);
            if (tuple == nullptr) {
                refuseRow("aggregate", "the tuple a row writes a member of is not there");
            }
            // The tuple is written through the type it was made with: a state tuple the
            // repetition's slot holds has the state's type, not the repetition's value type.
            const auto *declared  = static_cast<const TupleType *>(ctype);
            const auto *tupleType = tuple->type() != nullptr ? tuple->type() : declared;
            if (to.index >= tuple->size() || to.index >= tupleType->size()) {
                refuseRow(
                    "aggregate",
                    std::format(
                        "member {} of the tuple at position {} ({} fields)",
                        to.index,
                        position_,
                        tuple->size()));
            }
            tuple->set<slot_t>(to.index, source.value, tupleType);
        } else if (ctype != nullptr && ctype->code() == TypeCode::Struct) {
            auto *value = camel::core::rtdata::fromSlot<Struct *>(containerValue);
            if (value == nullptr) {
                refuseRow("aggregate", "the struct a row writes a member of is not there");
            }
            const auto *declared   = static_cast<const StructType *>(ctype);
            const auto *structType = value->type() != nullptr ? value->type() : declared;
            if (to.index >= value->size() || to.index >= structType->size()) {
                refuseRow(
                    "aggregate",
                    std::format(
                        "member {} of the struct at position {} ({} fields)",
                        to.index,
                        position_,
                        value->size()));
            }
            value->set<slot_t>(to.index, source.value, structType);
        } else if (ctype != nullptr && ctype->code() == TypeCode::Array) {
            // A construction of an array installs its operands into the array it made.
            auto *array = camel::core::rtdata::fromSlot<Array *>(containerValue);
            if (array == nullptr) {
                refuseRow("aggregate", "the array a row writes an element of is not there");
            }
            const auto *arrayType = static_cast<const ArrayType *>(ctype);
            // The construction's members are the array's elements, numbered flat: a shaped array
            // holds all its places in one run, and an operand of its construction is one place.
            if (to.index >= array->numel()) {
                refuseRow(
                    "aggregate",
                    std::format(
                        "member {} of the array at position {} ({} elements)",
                        to.index,
                        position_,
                        array->numel()));
            }
            array->set<slot_t>(to.index, source.value, arrayType);
        } else if (ctype != nullptr && ctype->code() == TypeCode::Function) {
            // A closure is a Bind: its context inputs are the captures its closure tuple holds, in
            // the order of that tuple.
            auto *function = camel::core::rtdata::fromSlot<::Function *>(containerValue);
            if (function == nullptr || function->tuple() == nullptr ||
                function->closureType() == nullptr) {
                refuseRow("aggregate", "the closure a row writes a capture of is not there");
            }
            const auto *closureType = function->closureType();
            Tuple *closure          = function->tuple();
            if (to.index >= closure->size() || to.index >= closureType->size()) {
                refuseRow(
                    "aggregate",
                    std::format(
                        "capture {} of the closure at position {} ({} captures)",
                        to.index,
                        position_,
                        closure->size()));
            }
            closure->set<slot_t>(to.index, source.value, closureType);
        } else {
            refuseRow(
                "aggregate",
                std::format(
                    "the value at position {} is not a tuple, array, struct or closure",
                    position_));
        }
        if (moving) {
            if (!source.inFrame) {
                refuseRow("source", "a Move writes a constant or a capture into a member");
            }
            releaseSlot(source.slot);
        }
    }

    /// One element of the array held in `to.index`: the array keeps a reference of its own; a
    /// Move then gives the source's reference back, so the element holds the one the source slot
    /// held.
    void installElement(const Ref &to, const Source &source, bool moving) {
        const gc_data_idx_t slot = static_cast<gc_data_idx_t>(to.index);
        if (!frameSlotOf(frame_, slot)) {
            refuseRow(
                "slot",
                std::format(
                    "a row writes an element of frame slot {} outside the frame",
                    to.index));
        }
        const Type *stype = slotTypeOf(frame_, slot);
        if (stype == nullptr || stype->code() != TypeCode::Array) {
            refuseRow(
                "element",
                std::format("frame slot {} holds no array to install an element into", to.index));
        }
        const auto *arrayType = static_cast<const ArrayType *>(stype);
        auto *array           = camel::core::rtdata::fromSlot<Array *>(
            frame_->get<slot_t>(static_cast<data_idx_t>(slot)));
        if (array == nullptr) {
            refuseRow("element", "the array a row installs an element into is not there");
        }
        if (const PositionTape *tape = positionTapeOf(slot)) {
            // A by-position EACH: the round writes its own place of the value the repetition
            // started with the rounds' count (`startEachValue`), the writes a sequential back end
            // makes in round order and a parallel one makes from its ranges at the same places.
            const int64_t round =
                camel::core::rtdata::fromSlot<int64_t>(frame_->get<slot_t>(tape->roundSlot));
            if (round < 0 || static_cast<uint64_t>(round) >= array->numel()) {
                refuseRow(
                    "element",
                    std::format(
                        "a row installs the element of round {} into a value of length {}",
                        round,
                        array->numel()));
            }
            array->setSlot(static_cast<uint64_t>(round), source.value, arrayType);
        } else if (isLastOnlyTape(slot)) {
            // A tape whose readers ask only the last entry: the first round fills the one cell it
            // was made with, every round after writes that cell with the entry it collected. The
            // tape stays one cell and never grows a block.
            if (array->size() == 0) {
                array->append(source.value, arrayType);
            } else {
                array->set(0, source.value, arrayType);
            }
        } else {
            array->append(source.value, arrayType);
        }
        if (moving) {
            if (!source.inFrame) {
                refuseRow("source", "a Move writes a constant or a capture into an element");
            }
            releaseSlot(source.slot);
        }
    }

    /// The operand an in-place operator was handed. The operator already ran and its result is in
    /// the result slot: when the result is the operand's own object the operator's answer keeps
    /// the reference the operand's slot held (the update received it handed over), and when it
    /// answered a copy of its own the operand's reference comes back. A Move takes the word out of
    /// the source slot: the same object's word leaves without a settle (the result slot holds that
    /// reference now), another object's reference is given back. A Copy keeps the source slot's
    /// reference and retains one more for the result that is the same object.
    void installOperator(const Ref &to, const Source &source, bool moving) {
        const gc_node_ref_t node = to.index;
        const gc_data_idx_t resultSlot =
            node < plan_.dataIndexByRef.size() ? plan_.dataIndexByRef[node] : 0;
        if (resultSlot == 0 || !frameSlotOf(frame_, resultSlot)) {
            refuseRow(
                "operator",
                std::format("an Operator row names node {}, which has no result slot", to.index));
        }
        const Object *result = camel::core::rtdata::fromSlot<Object *>(
            frame_->get<slot_t>(static_cast<data_idx_t>(resultSlot)));
        const bool same = result != nullptr && result == source.object;
        if (moving) {
            if (!source.inFrame) {
                refuseRow("source", "a Move hands a constant or a capture to an operator");
            }
            if (same) {
                // The answer is the operand's own object: the operator's answer keeps the
                // reference the operand held, and that reference is now the result slot's. The
                // source slot lets the word go without giving that reference back.
                (void)frame_->takeSlot(static_cast<data_idx_t>(source.slot));
            } else {
                releaseSlot(source.slot);
            }
        } else if (same) {
            retainValue(frame_, source.object);
        }
    }

    void drop(const Row &row) {
        if (row.from.kind != Holder::FrameSlot) {
            refuseRow("source", "a Drop reads a holder that holds no reference of the frame's");
        }
        const gc_data_idx_t slot = static_cast<gc_data_idx_t>(row.from.index);
        if (!frameSlotOf(frame_, slot)) {
            refuseRow(
                "slot",
                std::format("a row drops frame slot {} outside the frame's slots", row.from.index));
        }
        // A drop of an empty slot gives nothing back: no value is copied out of it or handed on,
        // so the empty read this guard is for does not happen here. A plan that drops a slot it
        // never filled is a defect the plan's own check reports, not a value used as a handle.
        // A drop is a value's last use: tell the observer before the slot is emptied.
        announceSlotReturned(
            frame_,
            slot,
            position_ < plan_.topo.size() ? plan_.topo[position_]
                                          : camel::runtime::kInvalidNodeRef);
        releaseSlot(slot);
    }

    /// The tuple in `from` unpacked into the ports, one counted member to one port in member
    /// order. Copy takes a reference for each port; a Move keeps none for itself and gives the
    /// tuple's reference back at the end, so the tuple a round made dies into its members.
    void unpack(const Row &row) {
        if (static_cast<size_t>(row.portsOffset) + row.portCount >
            plan_.slotRowUnpackPorts.size()) {
            refuseRow("unpack", "an Unpack row names ports outside the port table");
        }
        const Source source = readSource(plan_, frame_, row.from, position_);
        if (source.type == nullptr) {
            refuseRow("unpack", "the value an Unpack row reads has no type");
        }
        if (row.from.kind != Holder::FrameSlot && row.from.kind != Holder::Constant &&
            row.from.kind != Holder::Capture) {
            refuseRow("source", "an Unpack row reads a holder that is not a value source");
        }
        if (!row.unpackCopies && !source.inFrame) {
            refuseRow("source", "an Unpack that empties its source reads a constant or a capture");
        }
        const auto *ports = plan_.slotRowUnpackPorts.data() + row.portsOffset;
        // The ports are laid in one order: the state's counted members first, as ports of their
        // own, then one element port per collection the value hands on. A collection is an array
        // the repetition fills, and a member installed into one is carried whether or not the
        // count owns it: a plain member is the element's word, a counted one the array's
        // reference. The last as many members as there are element ports are the collections.
        uint32_t elementPorts = 0;
        while (elementPorts < row.portCount &&
               ports[row.portCount - 1 - elementPorts].kind == Holder::Element) {
            ++elementPorts;
        }
        const uint32_t statePorts = row.portCount - elementPorts;
        for (uint32_t i = 0; i < statePorts; ++i) {
            if (ports[i].kind == Holder::Element) {
                refuseRow(
                    "unpack",
                    std::format(
                        "an Unpack row at position {} names an element before a state port",
                        position_));
            }
        }
        if (elementPorts != 0 && source.type->code() != TypeCode::Tuple) {
            refuseRow(
                "unpack",
                std::format(
                    "an Unpack row at position {} installs {} elements of a value whose type '{}' "
                    "is not a tuple",
                    position_,
                    elementPorts,
                    source.type->toString()));
        }
        // The members are read through the type the value was made with: a state tuple the
        // repetition's slot holds has the state's type, not the repetition's value type.
        uint32_t stateCursor     = 0;
        uint32_t elementCursor   = 0;
        const auto installMember = [&](slot_t value, const Type *memberType, bool collection) {
            Ref target;
            if (collection) {
                if (elementCursor >= elementPorts) {
                    refuseRow(
                        "unpack",
                        std::format(
                            "an Unpack row at position {} has more collection members than its {} "
                            "element ports",
                            position_,
                            elementPorts));
                }
                target = ports[statePorts + elementCursor];
                ++elementCursor;
            } else {
                if (stateCursor >= statePorts) {
                    if (value != NullSlot) {
                        refuseRow(
                            "unpack",
                            std::format(
                                "the value at position {} has a counted member the row's {} ports "
                                "do not take",
                                position_,
                                row.portCount));
                    }
                    return;
                }
                target = ports[stateCursor];
                ++stateCursor;
            }
            Source one;
            one.value   = value;
            one.object  = camel::core::rtdata::fromSlot<Object *>(value);
            one.type    = memberType;
            one.counted = camel::runtime::isCountedType(memberType);
            // A collection is the array the repetition fills, and what a round hands it is the
            // array as that round left it: an entry that is a compact array is a prefix view of
            // it (the driver's `tapeEntryOf` reads the same), so the tape does not name the array
            // the next round appends to in place. The view's own reference comes back here; the
            // one the tape's element took is the tape's.
            if (collection && memberType != nullptr && memberType->code() == TypeCode::Array) {
                bool ownsEntry = false;
                const slot_t entry =
                    camel::execute::detail::tapeEntryOf(value, memberType, ownsEntry);
                if (ownsEntry) {
                    one.value  = entry;
                    one.object = camel::core::rtdata::fromSlot<Object *>(entry);
                    install(target, one, /*moving=*/false);
                    camel::core::rtdata::giveBackTracedCount(one.object);
                    return;
                }
            }
            install(target, one, /*moving=*/false);
        };
        if (source.type->code() == TypeCode::Tuple) {
            auto *tuple = camel::core::rtdata::fromSlot<Tuple *>(source.value);
            if (tuple == nullptr) {
                refuseRow("unpack", "the tuple an Unpack row reads is not there");
            }
            const auto *declared  = static_cast<const TupleType *>(source.type);
            const auto *tupleType = tuple->type() != nullptr ? tuple->type() : declared;
            if (tupleType->size() != tuple->size()) {
                refuseRow(
                    "unpack",
                    std::format(
                        "the tuple at position {} has {} fields and its type names {}",
                        position_,
                        tuple->size(),
                        tupleType->size()));
            }
            if (tupleType->size() < elementPorts) {
                refuseRow(
                    "unpack",
                    std::format(
                        "an Unpack row at position {} has {} element ports for a tuple of {} "
                        "members",
                        position_,
                        elementPorts,
                        tupleType->size()));
            }
            // The trailing element ports take the tuple's last members: the values the round
            // collects. Every member before them is a state value, and only the counted ones
            // have a port.
            const size_t stateMembers = tupleType->size() - elementPorts;
            for (size_t member = 0; member < tupleType->size(); ++member) {
                const Type *memberType = tupleType->typeAt(member);
                const bool collection  = member >= stateMembers;
                if (!collection && !isCountedType(memberType)) {
                    continue;
                }
                installMember(tuple->get<slot_t>(member), memberType, collection);
            }
            if (!row.unpackCopies && tuple->count() == 1) {
                // The move form empties the source, and its fields' references are the ports' now:
                // the fields come back before the tuple goes. A collector that releases at zero
                // drops them with the tuple; mark-sweep keeps a dead tuple's fields counted until
                // the sweep, and a round's result left behind would keep the state it handed over
                // counted -- the next round's write would find the state with a second holder and
                // copy instead of writing in place (the driver's `takeLoopRound` empties a round's
                // result the same way). A count above one names another holder that still reads
                // the tuple: this row does not hold its last name and leaves the fields alone.
                for (size_t member = 0; member < tupleType->size(); ++member) {
                    if (isCountedType(tupleType->typeAt(member))) {
                        tuple->set<slot_t>(member, NullSlot);
                    }
                }
            }
        } else if (source.type->code() == TypeCode::Struct) {
            auto *value = camel::core::rtdata::fromSlot<Struct *>(source.value);
            if (value == nullptr) {
                refuseRow("unpack", "the struct an Unpack row reads is not there");
            }
            const auto *declared   = static_cast<const StructType *>(source.type);
            const auto *structType = value->type() != nullptr ? value->type() : declared;
            if (structType->size() != value->size()) {
                refuseRow(
                    "unpack",
                    std::format(
                        "the struct at position {} has {} fields and its type names {}",
                        position_,
                        value->size(),
                        structType->size()));
            }
            for (size_t member = 0; member < structType->size(); ++member) {
                const Type *memberType = structType->typeAt(member);
                if (!isCountedType(memberType)) {
                    continue;
                }
                installMember(value->get<slot_t>(member), memberType, /*collection=*/false);
            }
            if (!row.unpackCopies && value->count() == 1) {
                // The same give-back as a tuple's: the move form empties the struct, so its counted
                // fields come back before it goes, and a collector that keeps a dead struct's
                // fields until the sweep cannot keep the state counted past the round.
                for (size_t member = 0; member < structType->size(); ++member) {
                    if (isCountedType(structType->typeAt(member))) {
                        value->set<slot_t>(member, NullSlot);
                    }
                }
            }
        } else {
            refuseRow(
                "unpack",
                std::format(
                    "the value at position {} has type '{}', which is not a tuple",
                    position_,
                    source.type->toString()));
        }
        if (stateCursor != statePorts || elementCursor != elementPorts) {
            refuseRow(
                "unpack",
                std::format(
                    "an Unpack row at position {} takes {} state ports and {} element ports of a "
                    "value that installs {} counted state members and {} elements",
                    position_,
                    statePorts,
                    elementPorts,
                    stateCursor,
                    elementCursor));
        }
        if (!row.unpackCopies) {
            releaseSlot(source.slot);
        }
    }

    /// The run in `from` spread into the holder `to` (an array's elements): every element of the
    /// run becomes an element of the holder. A Move gives the run's reference back at the end; a
    /// Copy keeps the run.
    void spread(const Row &row) {
        if (row.to.kind != Holder::Element) {
            refuseRow(
                "spread",
                std::format(
                    "a Spread row writes holder kind {} instead of an array's elements",
                    static_cast<int>(row.to.kind)));
        }
        const Source source = readSource(plan_, frame_, row.from, position_);
        {
            const gc_data_idx_t holderSlot = static_cast<gc_data_idx_t>(row.to.index);
            const Type *holderType =
                frameSlotOf(frame_, holderSlot) ? slotTypeOf(frame_, holderSlot) : nullptr;
            if (holderType != nullptr && holderType->code() == TypeCode::Stream) {
                // A repetition whose own value is a stream and whose round hands out a run: its
                // value's slot holds the recipe of the stream, and the run's elements are handed
                // out by that stream's consumption, one round's run at a time. There is no
                // collection the row fills; the round value keeps the run for the consumption, and
                // the run's own slot is given back where a spread that emptied it would.
                if (!row.unpackCopies) {
                    if (!source.inFrame) {
                        refuseRow(
                            "source",
                            "a Spread that empties its run reads a constant or a capture");
                    }
                    releaseSlot(source.slot);
                }
                return;
            }
        }
        if (source.type == nullptr || source.type->code() != TypeCode::Array) {
            refuseRow(
                "spread",
                std::format(
                    "the run at position {} has type '{}', which is not an array",
                    position_,
                    source.type != nullptr ? source.type->toString() : std::string("none")));
        }
        if (!row.unpackCopies && !source.inFrame) {
            refuseRow("source", "a Spread that empties its run reads a constant or a capture");
        }
        const gc_data_idx_t holderSlot = static_cast<gc_data_idx_t>(row.to.index);
        if (!frameSlotOf(frame_, holderSlot)) {
            refuseRow(
                "slot",
                std::format(
                    "a Spread row writes into frame slot {} outside the frame",
                    row.to.index));
        }
        const Type *htype = slotTypeOf(frame_, holderSlot);
        if (htype == nullptr || htype->code() != TypeCode::Array) {
            refuseRow(
                "spread",
                std::format("frame slot {} holds no array to spread a run into", row.to.index));
        }
        const auto *holderType = static_cast<const ArrayType *>(htype);
        auto *holder           = camel::core::rtdata::fromSlot<Array *>(
            frame_->get<slot_t>(static_cast<data_idx_t>(holderSlot)));
        if (holder == nullptr) {
            refuseRow("spread", "the array a run is spread into is not there");
        }
        auto *run = camel::core::rtdata::fromSlot<Array *>(source.value);
        if (run == nullptr) {
            refuseRow("spread", "the run a Spread row reads is not an array value");
        }
        const Type *elementType = holderType->firstDimensionElement();
        if (elementType == nullptr) {
            elementType = run->elemType();
        }
        const uint64_t count = run->size();
        for (uint64_t at = 0; at < count; ++at) {
            Source one;
            one.value   = camel::execute::loopRoundValue(run, at, elementType);
            one.object  = camel::core::rtdata::fromSlot<Object *>(one.value);
            one.type    = elementType;
            one.counted = isCountedType(elementType);
            install(row.to, one, /*moving=*/false);
        }
        if (!row.unpackCopies) {
            releaseSlot(source.slot);
        }
    }

    /// Clears a frame slot and gives back the reference the slot owned. A frame that holds counts
    /// gives it back as the clear replaces the slot's value (`Frame::set` releases the replaced
    /// counted value); a frame that does not hold counts owns nothing for a traced value here, only
    /// a Ref box or a counted Foreign handle, which this gives back. A row that hands the value on
    /// (a Move) does not clear the source with this: `moveSlot` carries the reference with the
    /// word.
    void releaseSlot(gc_data_idx_t slot) {
        if (!frame_->holdsCounts()) {
            const Type *type   = slotTypeOf(frame_, slot);
            const slot_t value = frame_->get<slot_t>(static_cast<data_idx_t>(slot));
            if (isCountedType(type) && value != NullSlot && value != ::DeadSlot &&
                value != camel::core::mm::kDebugUninitializedSlot) {
                auto *object = camel::core::rtdata::fromSlot<Object *>(value);
                if (object != nullptr) {
                    giveBackValue(frame_, object);
                }
            }
        }
        frame_->set(static_cast<data_idx_t>(slot), NullSlot);
    }

    /// A last-only collection tape of the repetition the rows at this position belong to: its slot
    /// and the positions of the repetition whose rounds fill it.
    struct LastOnlyTape {
        gc_data_idx_t slot;
        uint32_t begin;
        uint32_t end;
    };

    bool isLastOnlyTape(gc_data_idx_t slot) const {
        for (const LastOnlyTape &tape : lastOnlyTapes_) {
            if (tape.slot == slot && tape.begin <= position_ && position_ <= tape.end) {
                return true;
            }
        }
        return false;
    }

    /// The value of a by-position EACH (`join == Position`, a counted space): the slot holding the
    /// array the rounds fill and the slot holding the round the frame is at.
    struct PositionTape {
        gc_data_idx_t slot;
        gc_data_idx_t roundSlot;
    };

    const PositionTape *positionTapeOf(gc_data_idx_t slot) const {
        for (const PositionTape &tape : positionTapes_) {
            if (tape.slot == slot) {
                return &tape;
            }
        }
        return nullptr;
    }

    const ExecPlan &plan_;
    Frame *frame_;
    uint32_t position_;
    uint32_t scope_;
    std::vector<LastOnlyTape> lastOnlyTapes_;
    std::vector<PositionTape> positionTapes_;
};

} // namespace

namespace {

/// The executor's internal error for a read of a slot that holds no value: the row family, the
/// graph, the node, the slot and, where the reader knows it, the position.
[[noreturn]] void
refuseEmptyRead(const GCGraph &graph, gc_node_ref_t node, gc_data_idx_t slot, uint32_t position) {
    if (position != ExecPlan::kNotInPlan) {
        throw std::logic_error(
            std::format(
                "slot-row-exec-empty: node {} at position {} reads slot {} and the slot holds no "
                "value (graph {})",
                node,
                position,
                slot,
                graph.name()));
    }
    throw std::logic_error(
        std::format(
            "slot-row-exec-empty: node {} reads slot {} and the slot holds no value (graph {})",
            node,
            slot,
            graph.name()));
}

} // namespace

void refuseEmptySlot(
    const GCGraph &graph, gc_node_ref_t node, gc_data_idx_t slot, uint32_t position) {
    refuseEmptyRead(graph, node, slot, position);
}

void refuseEmptyInputs(const ExecPlan &plan, const Frame *frame, uint32_t position) {
    if (frame == nullptr || plan.graph == nullptr || position >= plan.topo.size() ||
        position >= plan.step.size()) {
        return;
    }
    const gc_node_ref_t node = plan.topo[position];
    const GCGraph &graph     = *plan.graph;
    // The kinds that read their inputs as values inside their own run. A PICK reads its condition
    // and its arms at different positions of its own, and a LOOP, EACH and JOIN hand their inputs
    // to the loop driver. A CALL and a FUNC have already had their arguments moved into the
    // callee's formals at the call boundary before the node is run (`applySlotRowsBeforeCall`),
    // and the row that reads an argument refuses an empty slot there, so their ordinary inputs are
    // not read here: on the caller's frame they may be spent by now.
    const camel::graph::NodeKind kind = graph.view().kindOf(node);
    if (kind != camel::graph::NodeKind::Oper && kind != camel::graph::NodeKind::Bind &&
        kind != camel::graph::NodeKind::Gate) {
        return;
    }
    const auto holdsNoValue = [&](const gc_node_ref_t input) {
        if (input >= plan.dataIndexByRef.size()) {
            return;
        }
        const gc_data_idx_t slot = plan.dataIndexByRef[input];
        if (slot <= 0 || !frameSlotOf(frame, slot)) {
            return; // a constant or a value the graph keeps in its static area
        }
        const camel::core::type::Type *type = graph.view().typeOf(input);
        if (slotHoldsNoValue(type, frame->get<slot_t>(static_cast<data_idx_t>(slot)))) {
            refuseEmptyRead(graph, node, slot, position);
        }
    };
    // A gate's value is its first ordinary input; the inputs after it are the reads of the
    // region's writes and are not what it reads as its value.
    if (kind == camel::graph::NodeKind::Gate) {
        const auto norm = graph.normInputsOf(node);
        if (!norm.empty()) {
            holdsNoValue(norm.front());
        }
        return;
    }
    for (const gc_node_ref_t input : graph.normInputsOf(node)) {
        holdsNoValue(input);
    }
    for (const gc_node_ref_t input : graph.withInputsOf(node)) {
        holdsNoValue(input);
    }
}

void applySlotRowsAtPosition(
    const ExecPlan &plan, Frame *frame, uint32_t position, uint32_t scope) {
    if (frame == nullptr) {
        return;
    }
    RowRunner runner(plan, frame, position, scope);
    for (const Row &row : plan.slotRowSegment(position, scope)) {
        runner.run(row);
    }
}

void applySlotRowsOwnedAtPosition(
    const ExecPlan &plan, Frame *frame, uint32_t position, uint32_t scope) {
    if (frame == nullptr) {
        return;
    }
    RowRunner runner(plan, frame, position, scope);
    for (const Row &row : plan.slotRowSegment(position, scope)) {
        if (row.scope != scope) {
            continue; // not a row this scope owns: every path through the position runs it
        }
        runner.run(row);
    }
}

void applySlotRowsCommonAtPosition(
    const ExecPlan &plan, Frame *frame, uint32_t position, uint32_t scope) {
    if (frame == nullptr) {
        return;
    }
    RowRunner runner(plan, frame, position, scope);
    for (const Row &row : plan.slotRowSegment(position, scope)) {
        if (row.scope != 0) {
            continue; // the arm's own rows at a merge run on the arm's instruction
        }
        runner.run(row);
    }
}

void applySlotRowsScopedAtPosition(
    const ExecPlan &plan, Frame *frame, uint32_t position, uint32_t scope) {
    if (frame == nullptr) {
        return;
    }
    RowRunner runner(plan, frame, position, scope);
    for (const Row &row : plan.slotRowSegment(position, scope)) {
        if (row.scope == 0) {
            continue; // every path runs these, so the shared instruction carries them
        }
        runner.run(row);
    }
}

void applySlotRowsBeforeCall(
    const ExecPlan &plan, Frame *caller, uint32_t position, uint32_t scope,
    const ExecPlan &calleePlan, Frame *callee) {
    if (caller == nullptr || callee == nullptr) {
        return;
    }
    const auto rows = plan.slotRowSegment(position, scope);
    for (const Row &row : rows) {
        if (!RowRunner::isCallRow(row)) {
            continue;
        }
        const size_t ordinal = row.to.index;
        if (ordinal >= calleePlan.calleePortSlots.size()) {
            refuseRow(
                "callee",
                std::format(
                    "formal {} of a callee with {} ports",
                    ordinal,
                    calleePlan.calleePortSlots.size()));
        }
        const gc_data_idx_t target = calleePlan.calleePortSlots[ordinal];
        if (target == 0) {
            continue; // a formal with no slot carries no value
        }
        if (!frameSlotOf(callee, target)) {
            refuseRow(
                "callee",
                std::format(
                    "formal {} lands in slot {} outside the callee's frame",
                    ordinal,
                    target));
        }
        const Source source = readSource(plan, caller, row.from, position);
        if (row.kind == Kind::Word) {
            // A plain argument: the callee's formal takes the caller's word narrowed to the
            // encoding the formal's declaration names -- the one rule every entry into a frame
            // follows (`formalSlotValue`, the narrowSlotByType of the slot's type) -- and the
            // caller's slot keeps its word. Nothing is counted.
            if (caller == callee && source.slot == target) {
                continue;
            }
            const Type *formalType = slotTypeOf(callee, target);
            callee->set(
                static_cast<data_idx_t>(target),
                formalType != nullptr
                    ? camel::runtime::formalSlotValue(formalType->code(), source.value)
                    : source.value);
            continue;
        }
        if (row.kind == Kind::Move) {
            if (!source.inFrame) {
                refuseRow("source", "a Move hands a constant or a capture to a callee formal");
            }
            if (caller == callee && source.slot == target) {
                // A frame handed to its callee under the same layout: the reference stays in the
                // slot it is in.
                continue;
            }
            // The argument's word and the reference the caller's slot held move into the formal
            // together; the formal settles the value it held before. The move empties the caller's
            // slot at the call, the value's last use there: tell the observer before it moves.
            announceSlotReturned(
                caller,
                source.slot,
                position < plan.topo.size() ? plan.topo[position]
                                            : camel::runtime::kInvalidNodeRef);
            callee->moveSlotFrom(
                *caller,
                static_cast<data_idx_t>(source.slot),
                static_cast<data_idx_t>(target));
        } else {
            if (source.counted) {
                retainValue(caller, source.object);
            }
            callee->set(static_cast<data_idx_t>(target), source.value);
        }
    }
}

slot_t applySlotRowsAtEnd(const ExecPlan &plan, Frame *frame) {
    if (frame == nullptr) {
        return NullSlot;
    }
    const uint32_t position = static_cast<uint32_t>(plan.topo.size());
    RowRunner runner(plan, frame, position, 0);
    slot_t result  = NullSlot;
    bool sawReturn = false;
    for (const Row &row : plan.slotRowSegment(position, 0)) {
        if ((row.kind == Kind::Copy || row.kind == Kind::Move || row.kind == Kind::Word) &&
            row.to.kind == Holder::Return) {
            sawReturn = true;
            if (row.to.index != 0) {
                refuseRow(
                    "return",
                    std::format(
                        "a Return row names result {}, and the graph answers result 0",
                        row.to.index));
            }
            const Source source =
                readSource(plan, frame, row.from, static_cast<uint32_t>(plan.topo.size()));
            if (row.kind == Kind::Word) {
                // A plain result: the caller takes the word as it stands; nothing is counted and
                // the tail slot keeps it.
                result = source.value;
                continue;
            }
            if (row.kind == Kind::Move) {
                if (!source.inFrame) {
                    refuseRow("source", "a Move to Return reads a constant or a capture");
                }
                // The result's word and the reference its slot holds leave the slot together: the
                // take empties the slot without a settle, and the caller's result slot takes the
                // word as it stands there -- the write to that slot settles the value it held
                // before. The counted result is never at zero on the way to its caller (a
                // give-back and a new reference would be two steps where this is one). A caller
                // whose result is dropped gives that one reference back at the call's return
                // (camel/execute/call_result.h, `finishCallResult`); a host entry takes the word
                // as it stands, with its reference (the host handle is the graph's other
                // destination, not covered here).
                result = frame->takeSlot(static_cast<data_idx_t>(source.slot));
                continue;
            }
            if (source.counted) {
                // A counted constant keeps the holder's reference and the word carries a second
                // one: the caller's result slot takes its own reference, so the constant's count
                // rises by one rather than the result being given back and taken again. A dropped
                // result gives that one back at the call's return.
                retainValue(frame, source.object);
            }
            result = source.value;
            continue;
        }
        runner.run(row);
    }
    if (!sawReturn && kInvalidNodeRef != plan.tailValueRef &&
        plan.tailValueRef < plan.dataIndexByRef.size()) {
        // A plain result has no rows: the table lays rows only for the values the count owns
        // (`valueIsCounted`), so the word the graph answers is the tail value itself -- the word
        // the node made in its slot, or the constant the tail names. A counted result always
        // moves or copies to Return(0) above.
        const bool isConstant =
            plan.graph != nullptr &&
            plan.graph->view().kindOf(plan.tailValueRef) == camel::graph::NodeKind::Data;
        if (isConstant) {
            const std::optional<slot_t> constant = plan.graph->view().constantOf(plan.tailValueRef);
            if (constant.has_value()) {
                result = *constant;
            }
        } else {
            const gc_data_idx_t tailSlot = plan.dataIndexByRef[plan.tailValueRef];
            if (tailSlot != 0 && frameSlotOf(frame, tailSlot)) {
                result = frame->get<slot_t>(tailSlot);
            }
        }
    }
    return result;
}

void validateSlotRowsForExecution(const GCGraph &graph, const ExecPlan &plan) {
    const uint32_t positionCount = static_cast<uint32_t>(plan.topo.size());
    const uint32_t armCount      = static_cast<uint32_t>(plan.branchArmEntries.size());
    const uint32_t loopCount     = static_cast<uint32_t>(plan.loops.size());
    const auto nodeAt            = [&](uint32_t position) -> const GCNode            *{
        if (position >= positionCount) {
            return nullptr;
        }
        const gc_node_ref_t node = plan.topo[position];
        return node < graph.nodeCount() ? graph.node(node) : nullptr;
    };
    const auto scopeOk = [&](uint32_t scope) {
        if (scope == 0 || scope <= armCount) {
            return true;
        }
        return scope - 1 - armCount < loopCount * 3u;
    };
    const auto checkSource = [&](const Ref &ref, uint32_t position) {
        if (ref.kind != Holder::FrameSlot && ref.kind != Holder::Constant &&
            ref.kind != Holder::Capture) {
            refuseRow(
                "source",
                std::format(
                    "a row at position {} reads holder kind {}",
                    position,
                    static_cast<int>(ref.kind)));
        }
        if (ref.kind == Holder::FrameSlot && ref.index == 0) {
            refuseRow("slot", std::format("a row at position {} reads slot zero", position));
        }
        if (ref.kind == Holder::Constant) {
            const GCNode *node = ref.index < graph.nodeCount() ? graph.node(ref.index) : nullptr;
            if (node == nullptr || graph.view().kindOf(ref.index) != camel::graph::NodeKind::Data ||
                !graph.view().constantOf(ref.index).has_value()) {
                refuseRow(
                    "constant",
                    std::format(
                        "a row at position {} reads node {} as a constant, and it is not one",
                        position,
                        ref.index));
            }
        }
        if (ref.kind == Holder::Capture) {
            const int32_t index       = static_cast<int32_t>(ref.index);
            const ::Tuple *staticArea = graph.staticArea();
            const bool ok =
                index != 0 && (index > 0 || (staticArea != nullptr &&
                                             static_cast<size_t>(-index) < staticArea->size()));
            if (!ok) {
                refuseRow(
                    "capture",
                    std::format(
                        "a row at position {} reads capture {} outside the frame",
                        position,
                        ref.index));
            }
        }
    };
    for (const ExecPlan::SlotRowSegment &segment : plan.slotRowSegments) {
        if (!scopeOk(segment.scope)) {
            refuseRow(
                "scope",
                std::format(
                    "a segment at position {} names scope {} ({} arms, {} repetitions)",
                    segment.position,
                    segment.scope,
                    armCount,
                    loopCount));
        }
        if (segment.end > plan.slotRows.size() || segment.begin > segment.end) {
            refuseRow(
                "scope",
                std::format(
                    "a segment at position {} names rows {}.{} outside the table of {}",
                    segment.position,
                    segment.begin,
                    segment.end,
                    plan.slotRows.size()));
        }
        const uint32_t position = segment.position;
        for (uint32_t at = segment.begin; at < segment.end; ++at) {
            const Row &row = plan.slotRows[at];
            switch (row.kind) {
            case Kind::Make:
            case Kind::Read:
                break;
            case Kind::Copy:
            case Kind::Move: {
                checkSource(row.from, position);
                if (row.kind == Kind::Move && row.from.kind != Holder::FrameSlot) {
                    refuseRow(
                        "source",
                        std::format(
                            "a Move row at position {} reads holder kind {}",
                            position,
                            static_cast<int>(row.from.kind)));
                }
                switch (row.to.kind) {
                case Holder::FrameSlot:
                    if (row.to.index == 0) {
                        refuseRow(
                            "slot",
                            std::format("a row at position {} writes slot zero", position));
                    }
                    break;
                case Holder::Aggregate: {
                    // A member row writes into the value the node at the position makes -- a
                    // construction (a tuple, an array or a struct) or a closure Bind -- or into
                    // the repetition's own tuple: the entry rows stand at the repetition's first
                    // position and the round and exit rows at the repetition's own position, and
                    // the tuple holds the state (k members) on the entry and round paths and the
                    // value (k state and s collection members) on the exit path.
                    bool loopRow   = false;
                    size_t members = 0;
                    if (segment.scope > armCount) {
                        const uint32_t past   = segment.scope - 1 - armCount;
                        const uint32_t index  = past / 3;
                        const uint32_t moment = past % 3;
                        if (index < loopCount) {
                            const ExecLoop &loop = plan.loops[index];
                            loopRow              = (moment == 0 && position == loop.begin) ||
                                                   (moment != 0 && position == loop.position);
                            if (loopRow) {
                                members = moment == 2 ? loop.stateCount + loop.collectionCount
                                                      : loop.stateCount;
                            }
                        }
                    }
                    if (loopRow) {
                        if (members == 0 || row.to.index >= members) {
                            refuseRow(
                                "aggregate",
                                std::format(
                                    "an Aggregate row at position {} (scope {}) names member {} of "
                                    "a "
                                    "repetition's tuple of {}",
                                    position,
                                    segment.scope,
                                    row.to.index,
                                    members));
                        }
                        break;
                    }
                    const GCNode *node = nodeAt(position);
                    const Type *type   = node != nullptr ? node->dataType() : nullptr;
                    // A construction makes a tuple, an array or a struct; a closure Bind makes a
                    // function value whose closure tuple holds the captures. The array's size is
                    // the template's, not the type's; its bound is the run's to check.
                    const bool container =
                        type != nullptr &&
                        (type->code() == TypeCode::Tuple || type->code() == TypeCode::Struct ||
                         type->code() == TypeCode::Array || type->code() == TypeCode::Function);
                    size_t fields = 0;
                    if (type != nullptr && type->code() == TypeCode::Tuple) {
                        fields = static_cast<const TupleType *>(type)->size();
                    } else if (type != nullptr && type->code() == TypeCode::Struct) {
                        fields = static_cast<const StructType *>(type)->size();
                    }
                    if (!container || (fields == 0 && type->code() != TypeCode::Array &&
                                       type->code() != TypeCode::Function)) {
                        refuseRow(
                            "aggregate",
                            std::format(
                                "an Aggregate row at position {} (scope {}, node kind {}, type "
                                "'{}') names a member, and the node there makes no container",
                                position,
                                segment.scope,
                                node != nullptr ? static_cast<int>(node->kind) : -1,
                                type != nullptr ? type->toString() : "none"));
                    }
                    if (fields != 0 && row.to.index >= fields) {
                        refuseRow(
                            "aggregate",
                            std::format(
                                "an Aggregate row at position {} names member {} of {}",
                                position,
                                row.to.index,
                                fields));
                    }
                    break;
                }
                case Holder::Element:
                    if (row.to.index == 0) {
                        refuseRow(
                            "element",
                            std::format(
                                "a row at position {} writes an element into slot zero",
                                position));
                    }
                    break;
                case Holder::Operator: {
                    if (position >= positionCount || row.to.index != plan.topo[position]) {
                        refuseRow(
                            "operator",
                            std::format(
                                "an Operator row at position {} names node {}, and the node there "
                                "is {}",
                                position,
                                row.to.index,
                                position < positionCount ? plan.topo[position] : kInvalidNodeRef));
                    }
                    break;
                }
                case Holder::Return:
                    if (position != positionCount || row.to.index != 0) {
                        refuseRow(
                            "return",
                            std::format(
                                "a Return row at position {} answers result {}",
                                position,
                                row.to.index));
                    }
                    break;
                case Holder::CalleeFormal: {
                    const GCNode *node = nodeAt(position);
                    const bool isCall =
                        node != nullptr &&
                        (graph.view().kindOf(plan.topo[position]) == camel::graph::NodeKind::Func ||
                         graph.view().kindOf(plan.topo[position]) == camel::graph::NodeKind::Call);
                    if (!isCall) {
                        refuseRow(
                            "callee",
                            std::format(
                                "a CalleeFormal row at position {} stands on no call",
                                position));
                    }
                    break;
                }
                default:
                    refuseRow(
                        "target",
                        std::format(
                            "a row at position {} writes holder kind {}",
                            position,
                            static_cast<int>(row.to.kind)));
                }
                break;
            }
            case Kind::Drop:
                if (row.from.kind != Holder::FrameSlot || row.from.index == 0) {
                    refuseRow(
                        "source",
                        std::format(
                            "a Drop row at position {} reads holder kind {}",
                            position,
                            static_cast<int>(row.from.kind)));
                }
                break;
            case Kind::Unpack: {
                checkSource(row.from, position);
                if (row.kind == Kind::Unpack && !row.unpackCopies &&
                    row.from.kind != Holder::FrameSlot) {
                    refuseRow(
                        "source",
                        std::format(
                            "an Unpack row at position {} empties a source that is no frame slot",
                            position));
                }
                if (static_cast<size_t>(row.portsOffset) + row.portCount >
                    plan.slotRowUnpackPorts.size()) {
                    refuseRow(
                        "unpack",
                        std::format(
                            "an Unpack row at position {} names ports {}.{} outside the table of "
                            "{}",
                            position,
                            row.portsOffset,
                            row.portCount,
                            plan.slotRowUnpackPorts.size()));
                }
                for (uint32_t p = 0; p < row.portCount; ++p) {
                    const Ref &port = plan.slotRowUnpackPorts[row.portsOffset + p];
                    const bool ok =
                        (port.kind == Holder::FrameSlot || port.kind == Holder::Element ||
                         port.kind == Holder::Aggregate) &&
                        port.index != 0;
                    if (!ok) {
                        refuseRow(
                            "unpack",
                            std::format(
                                "an Unpack row at position {} names a port of holder kind {} at "
                                "index {}",
                                position,
                                static_cast<int>(port.kind),
                                port.index));
                    }
                }
                if (row.from.kind == Holder::Constant) {
                    const GCNode *node = graph.node(row.from.index);
                    const Type *type   = node != nullptr ? node->dataType() : nullptr;
                    size_t counted     = 0;
                    if (type != nullptr && type->code() == TypeCode::Tuple) {
                        const auto *tupleType = static_cast<const TupleType *>(type);
                        for (size_t member = 0; member < tupleType->size(); ++member) {
                            counted += isCountedType(tupleType->typeAt(member)) ? 1 : 0;
                        }
                    } else if (type != nullptr && type->code() == TypeCode::Struct) {
                        const auto *structType = static_cast<const StructType *>(type);
                        for (size_t member = 0; member < structType->size(); ++member) {
                            counted += isCountedType(structType->typeAt(member)) ? 1 : 0;
                        }
                    } else {
                        refuseRow(
                            "unpack",
                            std::format(
                                "an Unpack row at position {} reads a constant that is no tuple or "
                                "struct",
                                position));
                    }
                    if (counted != row.portCount) {
                        refuseRow(
                            "unpack",
                            std::format(
                                "an Unpack row at position {} has {} ports for {} counted members",
                                position,
                                row.portCount,
                                counted));
                    }
                }
                break;
            }
            case Kind::Spread: {
                checkSource(row.from, position);
                if (row.kind == Kind::Spread && !row.unpackCopies &&
                    row.from.kind != Holder::FrameSlot) {
                    refuseRow(
                        "source",
                        std::format(
                            "a Spread row at position {} empties a source that is no frame slot",
                            position));
                }
                if (row.to.kind != Holder::Element || row.to.index == 0) {
                    refuseRow(
                        "spread",
                        std::format(
                            "a Spread row at position {} writes holder kind {} at index {}",
                            position,
                            static_cast<int>(row.to.kind),
                            row.to.index));
                }
                if (row.from.kind == Holder::Constant) {
                    const GCNode *node = graph.node(row.from.index);
                    const Type *type   = node != nullptr ? node->dataType() : nullptr;
                    if (type == nullptr || type->code() != TypeCode::Array) {
                        refuseRow(
                            "spread",
                            std::format(
                                "a Spread row at position {} reads a constant that is no array",
                                position));
                    }
                }
                break;
            }
            case Kind::Word: {
                // A plain value's word: the source is read, the target is written. The targets are
                // the ones a reference install has, except an in-place operator's operand (the
                // operator reads the word where it is) and the graph's result at its end.
                checkSource(row.from, position);
                switch (row.to.kind) {
                case Holder::FrameSlot:
                    if (row.to.index == 0) {
                        refuseRow(
                            "slot",
                            std::format("a Word row at position {} writes slot zero", position));
                    }
                    break;
                case Holder::Aggregate:
                    break;
                case Holder::Element:
                    if (row.to.index == 0) {
                        refuseRow(
                            "element",
                            std::format(
                                "a Word row at position {} writes an element into slot zero",
                                position));
                    }
                    break;
                case Holder::CalleeFormal: {
                    const GCNode *node = nodeAt(position);
                    const bool isCall =
                        node != nullptr &&
                        (graph.view().kindOf(plan.topo[position]) == camel::graph::NodeKind::Func ||
                         graph.view().kindOf(plan.topo[position]) == camel::graph::NodeKind::Call);
                    if (!isCall) {
                        refuseRow(
                            "callee",
                            std::format(
                                "a Word row at position {} names a callee formal and stands on no "
                                "call",
                                position));
                    }
                    break;
                }
                case Holder::Return:
                    if (position != positionCount || row.to.index != 0) {
                        refuseRow(
                            "return",
                            std::format(
                                "a Word row at position {} answers result {}",
                                position,
                                row.to.index));
                    }
                    break;
                default:
                    refuseRow(
                        "target",
                        std::format(
                            "a Word row at position {} writes holder kind {}",
                            position,
                            static_cast<int>(row.to.kind)));
                }
                break;
            }
            default:
                refuseRow(
                    "kind",
                    std::format(
                        "a row at position {} has kind {}",
                        position,
                        static_cast<int>(row.kind)));
            }
        }
    }
}

} // namespace camel::runtime
