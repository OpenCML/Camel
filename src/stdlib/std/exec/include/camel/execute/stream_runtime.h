// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "camel/core/rtdata/stream.h"

namespace camel::execute {

/// One consumption of a stream's recipe: a run of that recipe that has started, and that may have
/// stopped where it hands an element out (design/release/streams, section 6). What an activity
/// holds -- the state a stopped run needs to go on -- is the back end's, so this interface says
/// only what a holder may ask of one: go on, and are you finished. Nothing of a back end's walk
/// appears here; a back end implements this where its walk is.
///
/// An activity owns what its run holds: the frames a suspended walk stopped in are not the frame
/// pool's to take back (a pool is last in, first out, and a paused producer outlives the frames
/// opened after it), so letting the activity go is what frees them, and
/// that one destructor is the only exit, whether the run ended or was abandoned.
class StreamActivity {
  public:
    virtual ~StreamActivity();

    /// Goes on from where the run stopped, as far as it goes before it stops again.
    virtual void resume() = 0;
    /// Whether the run has reached the end of what it produces.
    virtual bool done() const = 0;
};

/// One consumption of a `Sequence` recipe: the recipe, and where *this* consumption has read up
/// to. The position is here and not in the value (design principles 5.4, "consuming a stream twice
/// runs it twice"): a value consumed by two `for`s is read twice, each time from the beginning, and
/// a copy of the value starts nothing (streams-core-spec, `SequenceStream`).
///
/// The elements are already there, so a pull is one index and the move past it: nothing is
/// executed and nothing is allocated. Reading the element at the index is the consumer's work (the
/// array or a range knows how to hand one out from the recipe's sequence at that position).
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
        return true;
    }
    /// The common protocol's "go on": for a sequence that is one position, and the element that
    /// position holds is read by whoever pulls (nextIndex).
    void resume() override {
        if (index_ < recipe_->count()) {
            ++index_;
        }
    }
    bool done() const override { return index_ >= recipe_->count(); }

  private:
    Stream *recipe_;
    std::size_t index_ = 0;
};

/// The activities one run holds. A value is a recipe and an activation belongs to the place that
/// pulls it, so the run keeps them here rather than in the value: a copy of a value starts nothing,
/// and two consumers driving one value drive two activities.
///
/// No front end builds a producer, so this holds nothing in a program this tree compiles and no
/// scheduler reads it.
class StreamRuntime {
  public:
    /// Takes an activity the run now holds, and answers it so the caller can drive it.
    StreamActivity &open(std::unique_ptr<StreamActivity> activity);
    /// How many activities this run holds.
    std::size_t size() const { return activities_.size(); }

  private:
    std::vector<std::unique_ptr<StreamActivity>> activities_;
};

} // namespace camel::execute