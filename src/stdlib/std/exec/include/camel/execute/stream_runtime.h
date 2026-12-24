// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <exception>
#include <memory>
#include <mutex>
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

class ResidentStreamSegment;

/// The prl-side way a segment asks the run's work pool to produce ahead. A script without one (a
/// read with no idle thread), or a run whose pool is absent (P = 1), never prefetches: its pulls
/// are the producer's only driver.
class ResidentStreamPrefetcher {
  public:
    virtual ~ResidentStreamPrefetcher() = default;
    /// Whether a prefetch token can be scheduled in this run.
    virtual bool available() const = 0;
    /// Schedules one batch of at most `kStreamSegmentQueueLimit` elements for `segment`.
    virtual void schedule(const std::shared_ptr<ResidentStreamSegment> &segment) = 0;
    /// Waits for the batch scheduled for `segment`, helping the pool with other work meanwhile.
    virtual void waitForBatch(const std::shared_ptr<ResidentStreamSegment> &segment) = 0;
};

void setResidentStreamPrefetcher(ResidentStreamPrefetcher *prefetcher);
ResidentStreamPrefetcher *residentStreamPrefetcher();

/// The state of one producer segment: the upstream activity (the producer's frame, program counter
/// and computed values), the bounded queue between producer and consumer, the running mark and the
/// request for one batch to be produced ahead. The wrapper activity is a handle to this state; a
/// prefetch token holds the state too, so a consumer that stops early cannot leave a token naming
/// a destroyed activity.
class ResidentStreamSegment : public std::enable_shared_from_this<ResidentStreamSegment> {
  public:
    ResidentStreamSegment(
        std::unique_ptr<camel::core::exec::StreamActivity> upstream,
        const camel::core::type::Type *elementType, bool producerMayRunFirst,
        ResidentStreamPrefetcher *prefetcher);
    ~ResidentStreamSegment();

    camel::core::exec::StreamAnswer resume();
    bool done() const;
    bool delivered(slot_t &element) const;
    bool fault(camel::core::error::Diagnostic &diagnosed) const;
    bool endedWith(slot_t &value) const;
    std::unique_ptr<camel::core::exec::StreamActivity> handover();

    bool producerMayRunFirst() const { return producerMayRunFirst_; }

    /// Produces one batch for the scheduled token, stopping at the queue bound, the end, a fault,
    /// a pending source, or a closed consumer. Only the token's thread calls this.
    void produceBatch();
    /// Takes the request to prefetch one batch, or refuses when the segment already has one, is
    /// full, or has nothing left to produce. The prefetching scheduler calls this before it pushes
    /// the batch token; `produceBatch` answers the token.
    bool beginPrefetch();
    /// Records a fault the token's batch could not answer as a stream answer.
    void fail(std::exception_ptr error);
    /// Marks the consumption finished. The state stays alive while a token holds it.
    void close();

  private:
    friend class ResidentStreamActivity;

    void finishPrefetch();

    /// One pull driven by the consumer itself (no schedule token is in flight).
    camel::core::exec::StreamAnswer pullOne();
    void retainSlot(slot_t value) const;
    void releaseSlot(slot_t value) const;
    void push(slot_t element);
    slot_t pop();
    void trace(const camel::core::rtdata::Object::RefRelocator &relocate);

    std::unique_ptr<camel::core::exec::StreamActivity> upstream_;
    const camel::core::type::Type *elementType_ = nullptr;
    ResidentStreamPrefetcher *prefetcher_       = nullptr;
    bool producerMayRunFirst_                   = false;
    bool prefetchEnabled_                       = false;
    bool tracerRegistered_                      = false;

    mutable std::mutex mutex_;
    std::array<slot_t, kStreamSegmentQueueLimit> queue_{};
    std::size_t head_     = 0;
    std::size_t count_    = 0;
    bool upstreamEnded_   = false;
    bool upstreamFaulted_ = false;
    bool upstreamPending_ = false;
    bool faultReported_   = false;
    bool lastWasElement_  = false;
    bool closed_           = false;
    bool prefetchInFlight_ = false;
    slot_t lastElement_   = NullSlot;
    camel::core::error::Diagnostic fault_;
    std::exception_ptr error_;
    /// A second resume of the same segment is a caller error, not a wait: the consumer of one
    /// stream consumption is one place. The producer may run ahead on another thread, but not two.
    std::atomic<bool> consumerActive_{false};
    /// The producer activity's running mark: a pull on the consumer thread and a prefetch batch on
    /// a worker both take it, so the upstream activity is entered by one thread at a time.
    std::atomic<bool> producerRunning_{false};
};

/// One producer segment as its consumer sees it. The upstream activity owns the producer's state
/// (its frame, program counter and whatever the producer has computed); this segment owns the
/// bounded queue between the producer and the consumer and the mark that says the producer is
/// running. A pull takes the oldest queued element or, when the queue is empty, asks the upstream
/// for one element, puts it in the queue and hands it out. `End`, `Fault` and `Pending` keep the
/// upstream's answers; a fault is reported once and the next pull is the end, as the producing
/// back end's own activity answers.
class ResidentStreamActivity final : public camel::core::exec::StreamActivity {
  public:
    explicit ResidentStreamActivity(std::shared_ptr<ResidentStreamSegment> segment);
    ~ResidentStreamActivity() override;

    camel::core::exec::StreamAnswer resume() override;
    bool done() const override;
    bool delivered(slot_t &element) const override;
    bool fault(camel::core::error::Diagnostic &diagnosed) const override;
    bool endedWith(slot_t &value) const override;
    std::unique_ptr<camel::core::exec::StreamActivity> handover() override;

    ResidentStreamSegment &segment() const { return *segment_; }

  private:
    std::shared_ptr<ResidentStreamSegment> segment_;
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