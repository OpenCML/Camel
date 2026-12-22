// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "camel/core/error/diagnostics.h"
#include "camel/core/rtdata/stream.h"
#include "camel/core/slot.h"

namespace camel::core::exec {

/// What one pull of a stream consumption answered. `Element` is a stretch that advanced and has a
/// value for its reader; `End` is the normal end; `Fault` is a fault of the producer, which the
/// consumer that asked for the element owns: outside a fault boundary it is thrown, inside one it
/// becomes the error value at that place. `Pending` is a consumption that is still open and has
/// nothing to hand over yet: the reader keeps its place and asks again after more input arrives.
/// Only a keyed EACH's group substream answers it directly; the loops that read one forward it.
enum class StreamAnswer : uint8_t { Element = 0, End = 1, Fault = 2, Pending = 3 };

/// One consumption of a stream, and the state it keeps while it runs. A value is a recipe and
/// nothing else: consuming it twice runs it twice, and a copy of the value starts nothing (design
/// principles 5.4). The state of a consumption therefore lives here, in the activity, and it
/// belongs to whoever opened it -- for a loop, that is the frame running the loop, and the plan
/// holds the activity's index in the frame's table of open iterations, never a pointer
/// (camel/runtime/exec_plan.h, `ExecLoop::cursorSlot`).
///
/// The activity owns no machine that has not started: opening it allocates nothing beyond its own
/// object, and letting it go is what releases whatever the run opened after it. Whatever the run
/// holds becomes free at the end, whether the run reached its end or was abandoned.
class StreamActivity {
  public:
    virtual ~StreamActivity();

    /// Goes on from where the run stopped, as far as it goes before it stops again. A producer
    /// that faults inside a fault boundary answers `Fault` and keeps the described diagnostic;
    /// outside one its fault leaves as the exception it was and the current report path handles it.
    virtual StreamAnswer resume() = 0;
    /// Whether the run has reached the end of what it produces and has no element left to hand
    /// out. A pending element keeps this false, so a reader that checks the end before asking for
    /// a value still reads the element the last pull produced.
    virtual bool done() const = 0;
    /// The element the last stretch handed out, when this consumption's elements arrive as values
    /// rather than as positions in a sequence. A consumption that reads by position hands none out:
    /// its reader takes the element out of the sequence at the position the pull answered, and a
    /// value beside that position would be a second answer to one question.
    virtual bool delivered(slot_t &element) const {
        (void)element;
        return false;
    }
    /// The diagnosed fault the last pull answered with `Fault`. False when the last pull answered
    /// an element or the end.
    virtual bool fault(core::error::Diagnostic &diagnosed) const {
        (void)diagnosed;
        return false;
    }
    /// The value this consumption ends with, when it has reached its normal end and that value is
    /// not the empty tuple. It is read once the consumption is done, without resuming it; a
    /// consumption that did not state one (a sequence, whose terminal is the empty tuple) answers
    /// false. A fault is not an ending and never reaches here.
    virtual bool endedWith(slot_t &value) const {
        (void)value;
        return false;
    }
    /// A consumption that has reached the stream it ends with gives the rest of its work to that
    /// child, and is not resumed again. The consumer puts the child where this activity stood
    /// (`FrameActivities::replace`); null when there is no such child.
    virtual std::unique_ptr<StreamActivity> handover() { return nullptr; }

    /// The number of elements this consumption has delivered, counting the elements a composite
    /// consumption delivered before this activity took its place. Reading it beside `endedWith` is
    /// the one terminal read: `present` is this count being nonzero, and an empty stream has none.
    std::int64_t deliveredRounds() const { return priorRounds_ + delivered_; }
    /// Counts the elements a composite consumption delivered before it handed this activity the
    /// rest of its stream (`handover`); the child's own deliveries come after them.
    void addPriorRounds(std::int64_t rounds) { priorRounds_ += rounds; }

  protected:
    /// Records the one element this consumption just handed out. It is counted here, at the point
    /// the activity produces an element, not whenever a consumer asks to read the last one again.
    void noteDelivered() { ++delivered_; }

  private:
    std::int64_t delivered_   = 0;
    std::int64_t priorRounds_ = 0;
};

/// Opens one consumption of a `Region` recipe. A region's elements are made by running the graph
/// and the construct the recipe names, and running a graph is a back end's work: the back end that
/// runs the consumer opens the producer (`streams note 2.2`). The slot is installed the way the
/// reference executor's graph caller is installed (`camel/execute/pass/detail/graph_caller.h`): the
/// interface is this header's and the answer is the module's, so the kernel names neither.
using RegionOpener = std::unique_ptr<StreamActivity> (*)(const Stream &recipe);

/// Installs the opener. It is one value for the thread -- the loop that opens a consumption asks
/// for it without being handed a run -- and it is installed by the back end running at that moment:
/// the reference executor, the bytecode VM, the JIT and the taskflow scheduler each install their
/// own at the event that opens a consumption. A run whose back end opened none cannot read a region
/// space, and says so where the loop is written rather than pulling nothing. The parallel scheduler
/// hands work to a hosted bytecode interpreter running beside it, so the slot belongs to the thread
/// whose back end opens the region rather than to the process.
void setRegionOpener(RegionOpener opener);
RegionOpener regionOpener();

/// One consumption of a `Sequence` recipe: the recipe, and where *this* consumption has read up
/// to. The elements are already there, so a pull is one index and the move past it: nothing is
/// executed and nothing is allocated. Reading the element at the index is the consumer's work (the
/// array or a range hands one out from the recipe's sequence at that position).
class SequenceActivity final : public StreamActivity {
  public:
    explicit SequenceActivity(Stream *recipe) : recipe_(recipe) {}

    /// The index this pull is for, and the move past it. False when this consumption has read
    /// everything: a pull after the end answers nothing more.
    bool nextIndex(std::size_t &index) {
        if (index_ >= recipe_->count()) {
            return false;
        }
        index = index_;
        ++index_;
        noteDelivered();
        return true;
    }
    /// The common protocol's "go on": for a sequence that is one position.
    StreamAnswer resume() override {
        if (index_ < recipe_->count()) {
            ++index_;
            noteDelivered();
            return StreamAnswer::Element;
        }
        return StreamAnswer::End;
    }
    bool done() const override { return index_ >= recipe_->count(); }
    /// Where this consumption has read up to. Two activities over one recipe each answer their
    /// own, from 0.
    std::size_t index() const { return index_; }
    Stream *recipe() const { return recipe_; }

  private:
    Stream *recipe_;
    std::size_t index_ = 0;
};

} // namespace camel::core::exec