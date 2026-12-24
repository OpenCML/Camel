// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "camel/core/exec/stream_activity.h"

namespace camel::execute {

/// The bound on the elements one producer segment holds ahead of its consumer. The same order as
/// the window of an EACH that hands out runs (`camel::runtime::kEachRunWindow`): a producer that
/// may run before it is asked is asked for one more element at a time while there is room, and
/// the queue refuses an element beyond this many. A single-threaded run asks for one element
/// only when its consumer pulls, so it holds at most one at a time.
inline constexpr std::size_t kStreamSegmentQueueLimit = 4;

/// One producer segment as its consumer sees it. The upstream activity owns the producer's state
/// (its frame, program counter and whatever the producer has computed); this segment owns the
/// bounded queue between the producer and the consumer and the mark that says the producer is
/// running. A pull takes the oldest queued element or, when the queue is empty, asks the upstream
/// for one element, puts it in the queue and hands it out. `End`, `Fault` and `Pending` keep the
/// upstream's answers; a fault is reported once and the next pull is the end, as the producing
/// back end's own activity answers.
class ResidentStreamActivity final : public camel::core::exec::StreamActivity {
  public:
    explicit ResidentStreamActivity(std::unique_ptr<camel::core::exec::StreamActivity> upstream);

    camel::core::exec::StreamAnswer resume() override;
    bool done() const override;
    bool delivered(slot_t &element) const override;
    bool fault(camel::core::error::Diagnostic &diagnosed) const override;
    bool endedWith(slot_t &value) const override;
    std::unique_ptr<camel::core::exec::StreamActivity> handover() override;

  private:
    /// Asks the upstream for its next answer and moves an element into the queue. A fault's
    /// diagnostic stays here until its consumer reads it.
    void pullOne();
    void push(slot_t element);
    slot_t pop();

    std::unique_ptr<camel::core::exec::StreamActivity> upstream_;
    std::array<slot_t, kStreamSegmentQueueLimit> queue_{};
    std::size_t head_     = 0;
    std::size_t count_    = 0;
    bool upstreamEnded_   = false;
    bool upstreamFaulted_ = false;
    bool upstreamPending_ = false;
    bool faultReported_   = false;
    bool lastWasElement_  = false;
    slot_t lastElement_   = NullSlot;
    camel::core::error::Diagnostic fault_;
    /// True while one thread is inside the producer. A second resume of the same segment is a
    /// caller error, not a wait: the segment's producer state is not shared between two pulls.
    std::atomic<bool> running_{false};
};

/// Wraps the producer activity a back end just opened for a `Region` or `Join` recipe. The back
/// end keeps the returned activity where it kept the opened one; a run with no wrapper installed
/// gets the activity back unchanged.
using ProducerActivityWrapper = std::unique_ptr<camel::core::exec::StreamActivity> (*)(
    const ::Stream &recipe, std::unique_ptr<camel::core::exec::StreamActivity> activity);

/// Installs this thread's wrapper for producer activities opened from a stream recipe. A back end
/// that opens a segment installs its own and restores the one it found; the slot belongs to the
/// thread whose back end opens the segment, not to the process.
void setProducerActivityWrapper(ProducerActivityWrapper wrapper);
ProducerActivityWrapper producerActivityWrapper();

/// Passes an opened producer activity through this thread's installed wrapper, when there is one.
std::unique_ptr<camel::core::exec::StreamActivity> wrapProducerActivity(
    const ::Stream &recipe, std::unique_ptr<camel::core::exec::StreamActivity> activity);

/// The activities one run holds. A value is a recipe and an activation belongs to the place that
/// pulls it, so the run keeps them here rather than in the value: a copy of a value starts nothing,
/// and two consumers driving one value drive two activities.
///
/// The activities themselves live in the kernel (camel/core/exec/stream_activity.h) because the
/// frame that opens one holds it, and the frame is the kernel's.
class StreamRuntime {
  public:
    /// Takes an activity the run now holds, and answers it so the caller can drive it.
    camel::core::exec::StreamActivity &
    open(std::unique_ptr<camel::core::exec::StreamActivity> activity);
    /// How many activities this run holds.
    std::size_t size() const { return activities_.size(); }

  private:
    std::vector<std::unique_ptr<camel::core::exec::StreamActivity>> activities_;
};

} // namespace camel::execute