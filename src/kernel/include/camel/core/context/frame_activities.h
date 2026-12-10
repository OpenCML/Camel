// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <memory>

#include "camel/core/exec/stream_activity.h"

namespace camel::core::context {

class Frame;

/// The activities a frame has opened: one per stream its loops are consuming. The plan names a
/// place in this table by index (`ExecLoop::cursorSlot`), never by pointer, because a frame moves
/// between pools and a pointer would outlive what it names. Two frames running the same loop --
/// the same graph node in two activations -- have a table each, so one consumption never reads
/// another's position.
///
/// The table dies with the frame: the frame pools release it on the same line that destroys the
/// frame, and a frame handed to another activation starts with none.
class FrameActivities {
  public:
    /// Takes an activity and answers the index it is known by in this frame's table.
    static std::size_t
    open(const Frame *frame, std::unique_ptr<camel::core::exec::StreamActivity> activity);
    /// The activity at `index`, or null when this frame has none there.
    static camel::core::exec::StreamActivity *at(const Frame *frame, std::size_t index);
    /// Drops the activity at `index`: the loop that opened it has ended.
    static void close(const Frame *frame, std::size_t index);
    /// Drops everything this frame opened: the frame is going back to the pool, whether the run
    /// reached the end of its loops or a fault abandons them.
    static void releaseAll(const Frame *frame);
};

} // namespace camel::core::context