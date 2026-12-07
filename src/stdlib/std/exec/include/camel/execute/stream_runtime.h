// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <memory>
#include <vector>

namespace camel::execute {

/// One consumption of a stream's recipe: a run of that recipe that has started, and that may have
/// stopped where it hands an element out (design/release/streams, section 6). What an activity
/// holds -- the state a stopped run needs to go on -- is the back end's, so this interface says
/// only what a holder may ask of one: go on, and are you finished. Nothing of a back end's walk
/// appears here; a back end implements this where its walk is.
///
/// An activity owns what its run holds: the frames a suspended walk stopped in are not the frame
/// pool's to take back (a pool is last in, first out, and a paused producer outlives the frames
/// opened after it -- streams-core-spec 180), so letting the activity go is what frees them, and
/// that one destructor is the only exit, whether the run ended or was abandoned.
class StreamActivity {
  public:
    virtual ~StreamActivity();

    /// Goes on from where the run stopped, as far as it goes before it stops again.
    virtual void resume() = 0;
    /// Whether the run has reached the end of what it produces.
    virtual bool done() const = 0;
};

/// The activities one run holds. A value is a recipe and an activation belongs to the place that
/// pulls it (streams-core-spec 7, D6), so the run keeps them here rather than in the value: a copy
/// of a value starts nothing, and two consumers driving one value drive two activities.
///
/// Nothing opens an activity yet: no front end builds a producer, so this holds nothing in any
/// program this tree can run today, and no scheduler reads it.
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