// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/stream_runtime.h"

#include "camel/utils/assert.h"

#include <utility>

namespace camel::execute {

namespace {

thread_local ProducerActivityWrapper producerActivityWrapper_ = nullptr;

/// Clears the segment's running mark however the producer's pull leaves it, so a thrown fault
/// does not leave a segment that can never be pulled again.
struct RunningMark {
    std::atomic<bool> &mark;
    ~RunningMark() { mark.store(false, std::memory_order_release); }
};

} // namespace

void setProducerActivityWrapper(ProducerActivityWrapper wrapper) {
    producerActivityWrapper_ = wrapper;
}

ProducerActivityWrapper producerActivityWrapper() { return producerActivityWrapper_; }

std::unique_ptr<camel::core::exec::StreamActivity> wrapProducerActivity(
    const ::Stream &recipe, std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    const ProducerActivityWrapper wrapper = producerActivityWrapper();
    if (wrapper == nullptr || activity == nullptr) {
        return activity;
    }
    return wrapper(recipe, std::move(activity));
}

ResidentStreamActivity::ResidentStreamActivity(
    std::unique_ptr<camel::core::exec::StreamActivity> upstream)
    : upstream_(std::move(upstream)) {
    GUARD(upstream_ != nullptr, "A producer segment owns the producer activity it wraps.");
}

void ResidentStreamActivity::push(slot_t element) {
    GUARD(
        count_ < kStreamSegmentQueueLimit,
        "A producer segment does not put an element beyond its queue bound.");
    queue_[(head_ + count_) % kStreamSegmentQueueLimit] = element;
    ++count_;
}

slot_t ResidentStreamActivity::pop() {
    GUARD(count_ != 0, "A producer segment pops an element only from a non-empty queue.");
    const slot_t element = queue_[head_];
    head_                = (head_ + 1) % kStreamSegmentQueueLimit;
    --count_;
    return element;
}

void ResidentStreamActivity::pullOne() {
    upstreamPending_                             = false;
    const camel::core::exec::StreamAnswer answer = upstream_->resume();
    switch (answer) {
    case camel::core::exec::StreamAnswer::Element: {
        slot_t element = NullSlot;
        GUARD(
            upstream_->delivered(element),
            "A producer segment answers an element with the element its consumer reads.");
        push(element);
        return;
    }
    case camel::core::exec::StreamAnswer::End:
        upstreamEnded_ = true;
        return;
    case camel::core::exec::StreamAnswer::Fault:
        upstreamEnded_   = true;
        upstreamFaulted_ = true;
        faultReported_   = false;
        GUARD(
            upstream_->fault(fault_),
            "A producer segment that answers a fault keeps the described diagnostic.");
        return;
    case camel::core::exec::StreamAnswer::Pending:
        upstreamPending_ = true;
        return;
    }
    GUARD(false, "A producer segment received an unknown stream answer.");
}

camel::core::exec::StreamAnswer ResidentStreamActivity::resume() {
    GUARD(
        !running_.exchange(true, std::memory_order_acquire),
        "A producer segment is never resumed by two pulls at the same time.");
    const RunningMark running{running_};
    if (count_ == 0 && !upstreamEnded_) {
        pullOne();
    }
    if (count_ != 0) {
        lastElement_    = pop();
        lastWasElement_ = true;
        noteDelivered();
        return camel::core::exec::StreamAnswer::Element;
    }
    lastWasElement_ = false;
    if (upstreamPending_) {
        return camel::core::exec::StreamAnswer::Pending;
    }
    if (upstreamFaulted_ && !faultReported_) {
        faultReported_ = true;
        return camel::core::exec::StreamAnswer::Fault;
    }
    return camel::core::exec::StreamAnswer::End;
}

bool ResidentStreamActivity::done() const { return count_ == 0 && upstreamEnded_; }

bool ResidentStreamActivity::delivered(slot_t &element) const {
    if (!lastWasElement_) {
        return false;
    }
    element = lastElement_;
    return true;
}

bool ResidentStreamActivity::fault(camel::core::error::Diagnostic &diagnosed) const {
    if (!upstreamFaulted_) {
        return false;
    }
    diagnosed = fault_;
    return true;
}

bool ResidentStreamActivity::endedWith(slot_t &value) const {
    if (count_ != 0 || !upstreamEnded_ || upstreamFaulted_) {
        return false;
    }
    return upstream_->endedWith(value);
}

std::unique_ptr<camel::core::exec::StreamActivity> ResidentStreamActivity::handover() {
    if (count_ != 0) {
        return nullptr;
    }
    // The composite that hands over has already given the child the rounds it delivered before
    // the handover (`StreamActivity::addPriorRounds`); adding this wrapper's count again would
    // count those elements twice.
    return upstream_->handover();
}

camel::core::exec::StreamActivity &
StreamRuntime::open(std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    activities_.push_back(std::move(activity));
    return *activities_.back();
}

} // namespace camel::execute