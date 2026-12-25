// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/stream_runtime.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/utils/assert.h"

#include <thread>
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
    ResidentStreamPrefetcher *prefetcher, bool shareable)
    : upstream_(std::move(upstream)), elementType_(elementType), prefetcher_(prefetcher),
      producerMayRunFirst_(producerMayRunFirst), shareable_(shareable),
      prefetchEnabled_(producerMayRunFirst && prefetcher != nullptr && prefetcher->available()) {
    GUARD(upstream_ != nullptr, "A producer segment owns the producer activity it wraps.");
    if (prefetchEnabled_ || shareable_) {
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
    if ((!prefetchEnabled_ && !shareable_) || elementType_ == nullptr || value == NullSlot ||
        value == DeadSlot || !elementType_->isGCTraced()) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object != nullptr) {
        camel::core::rtdata::retainTracedCount(object);
    }
}

void ResidentStreamSegment::releaseSlot(slot_t value) const {
    if ((!prefetchEnabled_ && !shareable_) || elementType_ == nullptr || value == NullSlot ||
        value == DeadSlot || !elementType_->isGCTraced()) {
        return;
    }
    auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(value);
    if (object != nullptr) {
        camel::core::rtdata::giveBackTracedCount(object);
    }
}

void ResidentStreamSegment::trace(const camel::core::rtdata::Object::RefRelocator &relocate) {
    if ((!prefetchEnabled_ && !shareable_) || elementType_ == nullptr ||
        !elementType_->isGCTraced()) {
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
    for (const std::shared_ptr<ResidentStreamReader> &reader : readers_) {
        relocateSlot(reader->lastElement);
    }
}

slot_t ResidentStreamSegment::push(slot_t element) {
    slot_t evicted = NullSlot;
    if (count_ == kStreamSegmentQueueLimit) {
        evicted = queue_[head_];
        head_   = (head_ + 1) % kStreamSegmentQueueLimit;
        --count_;
    }
    queue_[(head_ + count_) % kStreamSegmentQueueLimit] = element;
    ++count_;
    ++produced_;
    return evicted;
}

std::size_t ResidentStreamSegment::fastestNextLocked() const {
    std::size_t fastest = 0;
    for (const std::shared_ptr<ResidentStreamReader> &reader : readers_) {
        if (reader->next > fastest) {
            fastest = reader->next;
        }
    }
    return fastest;
}

bool ResidentStreamSegment::canProduceLocked() const {
    if (closed_ || upstreamEnded_ || upstreamFaulted_ || upstreamPending_ || error_ ||
        readers_.empty()) {
        return false;
    }
    return produced_ - fastestNextLocked() < kStreamSegmentQueueLimit;
}

bool ResidentStreamSegment::beginPrefetch() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!prefetchEnabled_ || prefetcher_ == nullptr || !prefetcher_->available() ||
        prefetchInFlight_ || !canProduceLocked()) {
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

bool ResidentStreamSegment::pullOne(camel::core::exec::StreamAnswer &answerOut) {
    if (producerRunning_.exchange(true, std::memory_order_acquire)) {
        return false;
    }
    const ProducerMark producerMark{producerRunning_};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        upstreamPending_ = false;
    }
    const camel::core::exec::StreamAnswer answer = upstream_->resume();
    answerOut                                    = answer;
    switch (answer) {
    case camel::core::exec::StreamAnswer::Element: {
        slot_t element = NullSlot;
        GUARD(
            upstream_->delivered(element),
            "A producer segment answers an element with the element its consumer reads.");
        retainSlot(element);
        slot_t evicted = NullSlot;
        bool kept      = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!closed_) {
                evicted = push(element);
                kept    = true;
            }
        }
        if (!kept) {
            releaseSlot(element);
        }
        if (evicted != NullSlot) {
            releaseSlot(evicted);
        }
        if (prefetcher_ != nullptr) {
            prefetcher_->recordProducerElement();
        }
        return true;
    }
    case camel::core::exec::StreamAnswer::End: {
        std::lock_guard<std::mutex> lock(mutex_);
        upstreamEnded_   = true;
        upstreamPending_ = false;
        return true;
    }
    case camel::core::exec::StreamAnswer::Fault: {
        camel::core::error::Diagnostic fault;
        const bool hasFault = upstream_->fault(fault);
        std::lock_guard<std::mutex> lock(mutex_);
        upstreamEnded_   = true;
        upstreamFaulted_ = true;
        upstreamPending_ = false;
        if (hasFault) {
            fault_ = std::move(fault);
        }
        return true;
    }
    case camel::core::exec::StreamAnswer::Pending: {
        std::lock_guard<std::mutex> lock(mutex_);
        upstreamPending_ = true;
        return true;
    }
    }
    GUARD(false, "A producer segment received an unknown stream answer.");
    return true;
}

camel::core::exec::StreamAnswer ResidentStreamSegment::resume(ResidentStreamReader &reader) {
    GUARD(
        !reader.resumeActive.exchange(true, std::memory_order_acquire),
        "A producer segment is never resumed by two consumers of the same reader at once.");
    const ConsumerMark consumer{reader.resumeActive};
    for (;;) {
        bool wait        = false;
        bool pull        = false;
        bool schedule    = false;
        bool yield       = false;
        slot_t released  = NullSlot;
        slot_t delivered = NullSlot;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            const std::size_t base = produced_ - count_;
            if (reader.next < base) {
                reader.detachRequested = true;
                reader.lastWasElement  = false;
                return camel::core::exec::StreamAnswer::Pending;
            }
            if (reader.next < produced_) {
                const std::size_t offset =
                    (head_ + (reader.next - base)) % kStreamSegmentQueueLimit;
                delivered             = queue_[offset];
                released              = reader.lastElement;
                reader.lastElement    = delivered;
                reader.lastWasElement = true;
                ++reader.next;
                retainSlot(delivered);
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
                reader.lastWasElement          = false;
                lock.unlock();
                std::rethrow_exception(error);
            }
            if (prefetchInFlight_) {
                // A batch that discovered the end or a fault has set that answer before it clears
                // its own mark; wait for the batch to let go before handing the answer out, so
                // `done` and `handover` see the same finished segment the answer describes.
                wait = true;
            } else if (upstreamEnded_) {
                reader.lastWasElement = false;
                if (upstreamFaulted_ && !reader.faultReported) {
                    reader.faultReported = true;
                    lock.unlock();
                    return camel::core::exec::StreamAnswer::Fault;
                }
                lock.unlock();
                return camel::core::exec::StreamAnswer::End;
            } else if (
                shareable_ && readers_.size() > 1 && prefetchEnabled_ && prefetcher_ != nullptr &&
                prefetcher_->available()) {
                if (producerRunning_.load(std::memory_order_acquire)) {
                    yield = true;
                } else {
                    schedule = true;
                }
            } else {
                pull = true;
            }
        }
        if (wait) {
            prefetcher_->waitForBatch(shared_from_this());
            std::this_thread::yield();
            continue;
        }
        if (yield) {
            std::this_thread::yield();
            continue;
        }
        if (schedule) {
            prefetcher_->schedule(shared_from_this());
            continue;
        }
        if (pull) {
            camel::core::exec::StreamAnswer answer;
            if (!pullOne(answer)) {
                bool inFlight = false;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    inFlight = prefetchInFlight_;
                }
                if (inFlight && prefetcher_ != nullptr) {
                    prefetcher_->waitForBatch(shared_from_this());
                    std::this_thread::yield();
                } else {
                    std::this_thread::yield();
                }
                continue;
            }
            if (answer == camel::core::exec::StreamAnswer::Pending) {
                reader.lastWasElement = false;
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
    if (producerRunning_.exchange(true, std::memory_order_acquire)) {
        // A consumer's own pull took the producer between the batch being scheduled and this token
        // running. Leave it the producer; the waiting consumer will retry after the pull.
        return;
    }
    const ProducerMark producerMark{producerRunning_};

    for (std::size_t produced = 0; produced < kStreamSegmentQueueLimit; ++produced) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!canProduceLocked()) {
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
            slot_t evicted = NullSlot;
            bool kept      = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!closed_) {
                    evicted = push(element);
                    kept    = true;
                }
            }
            if (!kept) {
                releaseSlot(element);
            }
            if (evicted != NullSlot) {
                releaseSlot(evicted);
            }
            if (prefetcher_ != nullptr) {
                prefetcher_->recordProducerElement();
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

std::shared_ptr<ResidentStreamReader> ResidentStreamSegment::openReader() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (closed_) {
        return nullptr;
    }
    auto reader = std::make_shared<ResidentStreamReader>();
    readers_.push_back(reader);
    return reader;
}

void ResidentStreamSegment::closeReader(const std::shared_ptr<ResidentStreamReader> &reader) {
    std::vector<slot_t> released;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (reader != nullptr) {
            for (auto it = readers_.begin(); it != readers_.end(); ++it) {
                if (*it == reader) {
                    readers_.erase(it);
                    break;
                }
            }
            if (reader->lastElement != NullSlot) {
                released.push_back(reader->lastElement);
            }
            reader->lastElement    = NullSlot;
            reader->lastWasElement = false;
        }
        if (readers_.empty() && !closed_) {
            closed_ = true;
            for (std::size_t i = 0; i < count_; ++i) {
                released.push_back(queue_[(head_ + i) % kStreamSegmentQueueLimit]);
            }
            count_ = 0;
            head_  = 0;
        }
    }
    for (const slot_t value : released) {
        releaseSlot(value);
    }
}

bool ResidentStreamSegment::needsDetach(const ResidentStreamReader &reader) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return reader.next < produced_ - count_;
}

bool ResidentStreamSegment::isOpen() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !closed_;
}

void ResidentStreamSegment::skip(ResidentStreamReader &reader, std::size_t position) {
    while (reader.next < position) {
        const camel::core::exec::StreamAnswer answer = resume(reader);
        if (answer != camel::core::exec::StreamAnswer::Element) {
            return;
        }
    }
}

bool ResidentStreamSegment::done(const ResidentStreamReader &reader) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return reader.next == produced_ && upstreamEnded_ && !error_ && !prefetchInFlight_;
}

bool ResidentStreamSegment::delivered(ResidentStreamReader &reader, slot_t &element) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!reader.lastWasElement) {
        return false;
    }
    element = reader.lastElement;
    return true;
}

bool ResidentStreamSegment::fault(
    const ResidentStreamReader &reader, camel::core::error::Diagnostic &diagnosed) const {
    (void)reader;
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

bool ResidentStreamSegment::endedWith(ResidentStreamReader &reader, slot_t &value) const {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (reader.next != produced_ || !upstreamEnded_ || upstreamFaulted_ || error_ ||
            prefetchInFlight_) {
            return false;
        }
    }
    return upstream_->endedWith(value);
}

std::unique_ptr<camel::core::exec::StreamActivity>
ResidentStreamSegment::handover(ResidentStreamReader &reader) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (reader.next != produced_ || !upstreamEnded_ || upstreamFaulted_ || error_ ||
            prefetchInFlight_) {
            return nullptr;
        }
    }
    return upstream_->handover();
}

void ResidentStreamSegment::close() {
    std::vector<slot_t> released;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
        for (const std::shared_ptr<ResidentStreamReader> &reader : readers_) {
            if (reader->lastElement != NullSlot) {
                released.push_back(reader->lastElement);
            }
            reader->lastElement    = NullSlot;
            reader->lastWasElement = false;
        }
        readers_.clear();
        for (std::size_t i = 0; i < count_; ++i) {
            released.push_back(queue_[(head_ + i) % kStreamSegmentQueueLimit]);
        }
        count_ = 0;
        head_  = 0;
    }
    for (const slot_t value : released) {
        releaseSlot(value);
    }
}

ResidentStreamActivity::ResidentStreamActivity(
    std::shared_ptr<ResidentStreamSegment> segment, const ::Stream *recipe,
    std::shared_ptr<ResidentStreamReader> reader)
    : segment_(std::move(segment)), recipe_(recipe), reader_(std::move(reader)) {
    GUARD(segment_ != nullptr, "A producer segment owns the upstream activity it wraps.");
    if (reader_ == nullptr) {
        reader_ = segment_->openReader();
    }
    GUARD(reader_ != nullptr, "A producer activity has a reader in its segment.");
}

ResidentStreamActivity::~ResidentStreamActivity() {
    if (segment_ != nullptr) {
        segment_->closeReader(reader_);
        if (recipe_ != nullptr && segment_->prefetcher() != nullptr) {
            segment_->prefetcher()->forgetSharedProducer(*recipe_);
        }
    }
}

void ResidentStreamActivity::detach() {
    GUARD(
        recipe_ != nullptr && segment_ != nullptr && reader_ != nullptr,
        "A detached reader reopens the recipe it was reading.");
    const camel::core::exec::RegionOpener opener = camel::core::exec::regionOpener();
    GUARD(opener != nullptr, "A detached reader opens a fresh producer through the run's opener.");
    std::unique_ptr<camel::core::exec::StreamActivity> fresh = opener(*recipe_);
    GUARD(fresh != nullptr, "A detached reader opens a fresh producer activity.");
    auto freshSegment = std::make_shared<ResidentStreamSegment>(
        std::move(fresh),
        segment_->elementType(),
        segment_->producerMayRunFirst(),
        segment_->prefetcher());
    auto freshReader = freshSegment->openReader();
    GUARD(freshReader != nullptr, "A detached reader opens a fresh producer segment.");
    freshSegment->skip(*freshReader, reader_->next);
    ResidentStreamPrefetcher *prefetcher = segment_->prefetcher();
    segment_->closeReader(reader_);
    if (prefetcher != nullptr) {
        prefetcher->forgetSharedProducer(*recipe_);
        prefetcher->recordSharedDetach();
    }
    segment_ = std::move(freshSegment);
    reader_  = std::move(freshReader);
}

camel::core::exec::StreamAnswer ResidentStreamActivity::resume() {
    for (;;) {
        if (segment_->needsDetach(*reader_)) {
            detach();
        }
        const camel::core::exec::StreamAnswer answer = segment_->resume(*reader_);
        if (reader_->detachRequested) {
            reader_->detachRequested = false;
            detach();
            continue;
        }
        if (answer == camel::core::exec::StreamAnswer::Element) {
            noteDelivered();
        }
        return answer;
    }
}

bool ResidentStreamActivity::done() const { return segment_->done(*reader_); }

bool ResidentStreamActivity::delivered(slot_t &element) const {
    return segment_->delivered(*reader_, element);
}

bool ResidentStreamActivity::fault(camel::core::error::Diagnostic &diagnosed) const {
    return segment_->fault(*reader_, diagnosed);
}

bool ResidentStreamActivity::endedWith(slot_t &value) const {
    return segment_->endedWith(*reader_, value);
}

std::unique_ptr<camel::core::exec::StreamActivity> ResidentStreamActivity::handover() {
    return segment_->handover(*reader_);
}

camel::core::exec::StreamActivity &
StreamRuntime::open(std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    activities_.push_back(std::move(activity));
    return *activities_.back();
}

} // namespace camel::execute
