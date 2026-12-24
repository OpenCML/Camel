// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/stream_runtime.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/utils/assert.h"

#include <utility>

namespace camel::execute {

namespace {

thread_local ProducerActivityWrapper producerActivityWrapper_ = nullptr;
thread_local ResidentStreamPrefetcher *residentStreamPrefetcher_ = nullptr;

/// Clears the consumer's running mark however the pull leaves it, so a thrown fault does not
/// leave a segment that can never be pulled again.
struct ConsumerMark {
    std::atomic<bool> &mark;
    ~ConsumerMark() { mark.store(false, std::memory_order_release); }
};

/// Clears the producer activity's running mark however the pull or batch leaves it.
struct ProducerMark {
    std::atomic<bool> &mark;
    ~ProducerMark() { mark.store(false, std::memory_order_release); }
};

} // namespace

void setProducerActivityWrapper(ProducerActivityWrapper wrapper) {
    producerActivityWrapper_ = wrapper;
}

ProducerActivityWrapper producerActivityWrapper() { return producerActivityWrapper_; }

void setResidentStreamPrefetcher(ResidentStreamPrefetcher *prefetcher) {
    residentStreamPrefetcher_ = prefetcher;
}

ResidentStreamPrefetcher *residentStreamPrefetcher() { return residentStreamPrefetcher_; }

std::unique_ptr<camel::core::exec::StreamActivity> wrapProducerActivity(
    const ::Stream &recipe, std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    const ProducerActivityWrapper wrapper = producerActivityWrapper();
    if (wrapper == nullptr || activity == nullptr) {
        return activity;
    }
    return wrapper(recipe, std::move(activity));
}

ResidentStreamSegment::ResidentStreamSegment(
    std::unique_ptr<camel::core::exec::StreamActivity> upstream,
    const camel::core::type::Type *elementType, bool producerMayRunFirst,
    ResidentStreamPrefetcher *prefetcher)
    : upstream_(std::move(upstream)), elementType_(elementType), prefetcher_(prefetcher),
      producerMayRunFirst_(producerMayRunFirst),
      prefetchEnabled_(producerMayRunFirst && prefetcher != nullptr && prefetcher->available()) {
    GUARD(upstream_ != nullptr, "A producer segment owns the producer activity it wraps.");
    if (prefetchEnabled_) {
        camel::core::mm::autoSpace().registerExternalRootTracer(
            this,
            "ResidentStreamSegment.queuedElements",
            [this](const camel::core::rtdata::Object::RefRelocator &relocate) { trace(relocate); });
        tracerRegistered_ = true;
    }
}

ResidentStreamSegment::~ResidentStreamSegment() {
    if (tracerRegistered_) {
        camel::core::mm::autoSpace().unregisterExternalRootTracer(this);
    }
    close();
}

void ResidentStreamSegment::retainSlot(slot_t value) const {
    if (!prefetchEnabled_ || elementType_ == nullptr || value == NullSlot || value == DeadSlot ||
        !elementType_->isGCTraced()) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object != nullptr) {
        camel::core::rtdata::retainTracedCount(object);
    }
}

void ResidentStreamSegment::releaseSlot(slot_t value) const {
    if (!prefetchEnabled_ || elementType_ == nullptr || value == NullSlot || value == DeadSlot ||
        !elementType_->isGCTraced()) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object != nullptr) {
        camel::core::rtdata::giveBackTracedCount(object);
    }
}

void ResidentStreamSegment::trace(const camel::core::rtdata::Object::RefRelocator &relocate) {
    if (!prefetchEnabled_ || elementType_ == nullptr || !elementType_->isGCTraced()) {
        return;
    }
    const auto relocateSlot = [&](slot_t &value) {
        if (value == NullSlot || value == DeadSlot) {
            return;
        }
        auto *&object = *reinterpret_cast<camel::core::rtdata::Object **>(&value);
        object        = relocate(
            object,
            elementType_,
            camel::core::rtdata::RefTraceInfo{
                .owner     = nullptr,
                .ownerType = nullptr,
                .slotType  = elementType_,
                .ownerKind = "ResidentStreamSegment",
                .slotName  = {},
                .slotIndex = camel::core::rtdata::RefTraceInfo::npos,
            });
    };
    std::lock_guard<std::mutex> lock(mutex_);
    for (std::size_t i = 0; i < count_; ++i) {
        relocateSlot(queue_[(head_ + i) % kStreamSegmentQueueLimit]);
    }
    relocateSlot(lastElement_);
}

void ResidentStreamSegment::push(slot_t element) {
    GUARD(
        count_ < kStreamSegmentQueueLimit,
        "A producer segment does not put an element beyond its queue bound.");
    queue_[(head_ + count_) % kStreamSegmentQueueLimit] = element;
    ++count_;
}

slot_t ResidentStreamSegment::pop() {
    GUARD(count_ != 0, "A producer segment pops an element only from a non-empty queue.");
    const slot_t element = queue_[head_];
    head_                = (head_ + 1) % kStreamSegmentQueueLimit;
    --count_;
    return element;
}

bool ResidentStreamSegment::beginPrefetch() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!prefetchEnabled_ || prefetcher_ == nullptr || !prefetcher_->available() || closed_ ||
        upstreamEnded_ || upstreamFaulted_ || upstreamPending_ || prefetchInFlight_ || error_ ||
        count_ >= kStreamSegmentQueueLimit) {
        return false;
    }
    prefetchInFlight_ = true;
    return true;
}

void ResidentStreamSegment::finishPrefetch() {
    std::lock_guard<std::mutex> lock(mutex_);
    prefetchInFlight_ = false;
}

void ResidentStreamSegment::fail(std::exception_ptr error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!error_) {
        error_ = std::move(error);
    }
    prefetchInFlight_ = false;
    upstreamPending_  = false;
}

camel::core::exec::StreamAnswer ResidentStreamSegment::pullOne() {
    GUARD(
        !producerRunning_.exchange(true, std::memory_order_acquire),
        "A producer activity is resumed by one thread at a time.");
    const ProducerMark producerMark{producerRunning_};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        upstreamPending_ = false;
    }
    const camel::core::exec::StreamAnswer answer = upstream_->resume();
    switch (answer) {
    case camel::core::exec::StreamAnswer::Element: {
        slot_t element = NullSlot;
        GUARD(
            upstream_->delivered(element),
            "A producer segment answers an element with the element its consumer reads.");
        retainSlot(element);
        bool kept = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!closed_ && count_ < kStreamSegmentQueueLimit) {
                push(element);
                kept = true;
            }
        }
        if (!kept) {
            releaseSlot(element);
        }
        return answer;
    }
    case camel::core::exec::StreamAnswer::End: {
        std::lock_guard<std::mutex> lock(mutex_);
        upstreamEnded_   = true;
        upstreamPending_ = false;
        return answer;
    }
    case camel::core::exec::StreamAnswer::Fault: {
        camel::core::error::Diagnostic fault;
        const bool hasFault = upstream_->fault(fault);
        std::lock_guard<std::mutex> lock(mutex_);
        upstreamEnded_   = true;
        upstreamFaulted_ = true;
        upstreamPending_ = false;
        faultReported_   = false;
        if (hasFault) {
            fault_ = std::move(fault);
        }
        return answer;
    }
    case camel::core::exec::StreamAnswer::Pending: {
        std::lock_guard<std::mutex> lock(mutex_);
        upstreamPending_ = true;
        return answer;
    }
    }
    GUARD(false, "A producer segment received an unknown stream answer.");
    return camel::core::exec::StreamAnswer::End;
}

camel::core::exec::StreamAnswer ResidentStreamSegment::resume() {
    GUARD(
        !consumerActive_.exchange(true, std::memory_order_acquire),
        "A producer segment is never resumed by two consumers at the same time.");
    const ConsumerMark consumer{consumerActive_};
    for (;;) {
        bool wait       = false;
        bool pull       = false;
        slot_t released = NullSlot;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (count_ != 0) {
                released        = lastElement_;
                lastElement_    = pop();
                lastWasElement_ = true;
                lock.unlock();
                if (released != NullSlot) {
                    releaseSlot(released);
                }
                if (prefetchEnabled_ && prefetcher_ != nullptr && prefetcher_->available()) {
                    prefetcher_->schedule(shared_from_this());
                }
                return camel::core::exec::StreamAnswer::Element;
            }
            if (error_) {
                const std::exception_ptr error = error_;
                lastWasElement_                = false;
                lock.unlock();
                std::rethrow_exception(error);
            }
            if (prefetchInFlight_) {
                // A batch that discovered the end or a fault has set that answer before it clears
                // its own mark; wait for the batch to let go before handing the answer out, so
                // `done` and `handover` see the same finished segment the answer describes.
                wait = true;
            } else if (upstreamEnded_) {
                lastWasElement_ = false;
                if (upstreamFaulted_ && !faultReported_) {
                    faultReported_ = true;
                    lock.unlock();
                    return camel::core::exec::StreamAnswer::Fault;
                }
                lock.unlock();
                return camel::core::exec::StreamAnswer::End;
            } else {
                pull = true;
            }
        }
        if (wait) {
            prefetcher_->waitForBatch(shared_from_this());
            continue;
        }
        if (pull) {
            const camel::core::exec::StreamAnswer answer = pullOne();
            if (answer == camel::core::exec::StreamAnswer::Pending) {
                lastWasElement_ = false;
                return answer;
            }
        }
    }
}

void ResidentStreamSegment::produceBatch() {
    // The running mark is cleared before the in-flight mark, so a consumer never sees the batch
    // finished while its producer thread is still leaving the upstream activity.
    struct Finish {
        ResidentStreamSegment *segment;
        ~Finish() { segment->finishPrefetch(); }
    } finish{this};
    GUARD(
        !producerRunning_.exchange(true, std::memory_order_acquire),
        "A producer activity is resumed by one thread at a time.");
    const ProducerMark producerMark{producerRunning_};

    for (std::size_t produced = 0; produced < kStreamSegmentQueueLimit; ++produced) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_ || upstreamEnded_ || upstreamFaulted_ || upstreamPending_ ||
                count_ >= kStreamSegmentQueueLimit) {
                return;
            }
        }
        camel::core::exec::StreamAnswer answer;
        try {
            answer = upstream_->resume();
        } catch (...) {
            producerRunning_.store(false, std::memory_order_release);
            fail(std::current_exception());
            return;
        }
        if (answer == camel::core::exec::StreamAnswer::Element) {
            slot_t element = NullSlot;
            GUARD(
                upstream_->delivered(element),
                "A producer segment answers an element with the element its consumer reads.");
            retainSlot(element);
            bool kept = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!closed_ && count_ < kStreamSegmentQueueLimit) {
                    push(element);
                    kept = true;
                }
            }
            if (!kept) {
                releaseSlot(element);
            }
            continue;
        }
        if (answer == camel::core::exec::StreamAnswer::Fault) {
            try {
                camel::core::error::Diagnostic fault;
                const bool hasFault = upstream_->fault(fault);
                std::lock_guard<std::mutex> lock(mutex_);
                upstreamEnded_   = true;
                upstreamFaulted_ = true;
                upstreamPending_ = false;
                faultReported_   = false;
                if (hasFault) {
                    fault_ = std::move(fault);
                }
            } catch (...) {
                producerRunning_.store(false, std::memory_order_release);
                fail(std::current_exception());
            }
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            upstreamPending_ = (answer == camel::core::exec::StreamAnswer::Pending);
            upstreamEnded_   = (answer == camel::core::exec::StreamAnswer::End);
        }
        return;
    }
}

bool ResidentStreamSegment::done() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_ == 0 && upstreamEnded_ && !error_ && !prefetchInFlight_;
}

bool ResidentStreamSegment::delivered(slot_t &element) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!lastWasElement_) {
        return false;
    }
    element = lastElement_;
    return true;
}

bool ResidentStreamSegment::fault(camel::core::error::Diagnostic &diagnosed) const {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!upstreamFaulted_ || error_) {
            return false;
        }
    }
    // The fault record is written once, before `upstreamFaulted_` becomes visible, so it can be
    // copied without the state lock; copying a diagnostic may allocate, and no allocator work is
    // done under this state's lock.
    diagnosed = fault_;
    return true;
}

bool ResidentStreamSegment::endedWith(slot_t &value) const {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (count_ != 0 || !upstreamEnded_ || upstreamFaulted_ || error_ || prefetchInFlight_) {
            return false;
        }
    }
    return upstream_->endedWith(value);
}

std::unique_ptr<camel::core::exec::StreamActivity> ResidentStreamSegment::handover() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (count_ != 0 || !upstreamEnded_ || upstreamFaulted_ || error_ || prefetchInFlight_) {
            return nullptr;
        }
    }
    return upstream_->handover();
}

void ResidentStreamSegment::close() {
    std::array<slot_t, kStreamSegmentQueueLimit + 1> released{};
    std::size_t releasedCount = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
        while (count_ != 0) {
            released[releasedCount++] = pop();
        }
        if (lastElement_ != NullSlot) {
            released[releasedCount++] = lastElement_;
        }
        lastElement_    = NullSlot;
        lastWasElement_ = false;
    }
    for (std::size_t i = 0; i < releasedCount; ++i) {
        releaseSlot(released[i]);
    }
}

ResidentStreamActivity::ResidentStreamActivity(std::shared_ptr<ResidentStreamSegment> segment)
    : segment_(std::move(segment)) {
    GUARD(segment_ != nullptr, "A producer segment owns the upstream activity it wraps.");
}

ResidentStreamActivity::~ResidentStreamActivity() {
    if (segment_ != nullptr) {
        segment_->close();
    }
}

camel::core::exec::StreamAnswer ResidentStreamActivity::resume() {
    const camel::core::exec::StreamAnswer answer = segment_->resume();
    if (answer == camel::core::exec::StreamAnswer::Element) {
        noteDelivered();
    }
    return answer;
}

bool ResidentStreamActivity::done() const { return segment_->done(); }

bool ResidentStreamActivity::delivered(slot_t &element) const {
    return segment_->delivered(element);
}

bool ResidentStreamActivity::fault(camel::core::error::Diagnostic &diagnosed) const {
    return segment_->fault(diagnosed);
}

bool ResidentStreamActivity::endedWith(slot_t &value) const { return segment_->endedWith(value); }

std::unique_ptr<camel::core::exec::StreamActivity> ResidentStreamActivity::handover() {
    return segment_->handover();
}

camel::core::exec::StreamActivity &
StreamRuntime::open(std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    activities_.push_back(std::move(activity));
    return *activities_.back();
}

} // namespace camel::execute
