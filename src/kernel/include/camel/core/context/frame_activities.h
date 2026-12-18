// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <memory>

#include "camel/core/exec/stream_activity.h"

namespace camel::core::context {

class Frame;

/// The activities one frame has opened: one per stream its loops are reading. The plan gives each
/// such loop a place in this table (`ExecLoop::cursorSlot`, the ordinal of the stream loops), so a
/// read chooses the activity by a subscript, not by a search through the shared table: a loop asks
/// for its activity once a round and a round is where a stream is read. A worker keeps the frames
/// it has looked at in a thread-local cache, so that read takes no shared lock; opening, closing,
/// replacing and releasing take only the bucket the frame belongs to.
///
/// A table belongs to one context, which owns it and destroys it with itself. Frames reach the
/// table through the graph's record (`FrameLayout::activityTable`), written by the frame pool or
/// active-frame store that acquires a frame for the context whose pass is running. Two contexts in
/// one process therefore have two tables, and an execution in one context cannot drop the
/// activities of a frame of the other.
///
/// Two frames running the same loop -- the same node in two activations -- have a table each, so a
/// consumption never reads another's position, and a recursive call of the same function reads its
/// own. The table dies with the frame: every pool releases it when the frame goes back, before the
/// frame can be handed to another activation, and a frame handed to another activation starts with
/// none. A frame can go back on a worker other than the one that ran it.
class FrameActivities {
  public:
    FrameActivities();
    ~FrameActivities();
    FrameActivities(const FrameActivities &)            = delete;
    FrameActivities &operator=(const FrameActivities &) = delete;
    FrameActivities(FrameActivities &&)                 = delete;
    FrameActivities &operator=(FrameActivities &&)      = delete;

    /// Opens `activity` at `place` in this frame's table, growing the table to that place. A frame
    /// that belongs to no context has no table to open in; that is an invariant violation, and the
    /// call reports it instead of dropping the activity.
    static void open(
        const Frame *frame, std::size_t place,
        std::unique_ptr<camel::core::exec::StreamActivity> activity);
    /// The activity at `place`, or null when this frame has none there. A frame of no context has
    /// no table and therefore none.
    static camel::core::exec::StreamActivity *at(const Frame *frame, std::size_t place);
    /// Drops the activity at `place`: the loop that opened it has ended.
    static void close(const Frame *frame, std::size_t place);
    /// Gives the place to `activity`: a consumption that handed its remaining work to a child
    /// (a JOIN's last segment is the stream it ends with) puts the child where it stood, so the
    /// consumer keeps reading the same place and the chain does not grow a frame per handover.
    static void replace(
        const Frame *frame, std::size_t place,
        std::unique_ptr<camel::core::exec::StreamActivity> activity);
    /// Drops everything this frame opened: the frame is going back to the pool, whether the run
    /// reached the end of its loops or a fault abandons them. Safe from any worker that gives the
    /// frame back; activities are destroyed outside the table's lock, so an activity freeing a
    /// suspended frame may drop that frame's activities through here again.
    static void releaseAll(const Frame *frame);

    /// Enters one pass execution on this table. The table counts the executions that are open on
    /// it, including nested ones and ones a running program asks for; an execution that leaves
    /// while another is still open leaves the activities to the outer execution.
    void enterPass();
    /// Leaves one pass execution on this table. When it was the outermost execution of this table,
    /// every activity the run left unfinished is dropped while the context and its frames are
    /// alive. An execution in another context leaves this table alone.
    void leavePass();

  private:
    struct State;
    static State *stateFor(const Frame *frame);
    std::unique_ptr<State> state_;
};

} // namespace camel::core::context