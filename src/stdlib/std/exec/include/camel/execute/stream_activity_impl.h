// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/error/diagnostics.h"
#include "camel/core/error/runtime.h"
#include "camel/core/exec/stream_activity.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/aggregate.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/composite/stream.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/loop_driver.h"
#include "camel/execute/stream_runtime.h"
#include "camel/utils/assert.h"

#include <memory>
#include <utility>

namespace camel::execute {

/// One consumption of a `Failed` recipe: the one failed element, then the end. The error was made
/// where the fault crossed the boundary; a pull yields it once and the consumer treats it like any
/// other element of the stream's fallible element type.
class FailedStreamActivity final : public camel::core::exec::StreamActivity {
  public:
    explicit FailedStreamActivity(slot_t element) : element_(element) {}

    camel::core::exec::StreamAnswer resume() override {
        if (pending_) {
            pending_ = false;
            ended_   = true;
            return camel::core::exec::StreamAnswer::End;
        }
        if (ended_) {
            return camel::core::exec::StreamAnswer::End;
        }
        pending_ = true;
        ended_   = true;
        noteDelivered();
        return camel::core::exec::StreamAnswer::Element;
    }
    bool done() const override { return ended_ && !pending_; }
    bool delivered(slot_t &element) const override {
        if (!pending_) {
            return false;
        }
        element = element_;
        return true;
    }

  private:
    slot_t element_ = NullSlot;
    bool pending_   = false;
    bool ended_     = false;
};

/// One consumption of a `Queue` recipe: an element while the router has one queued, Pending while
/// the queue is open and empty, End after the router closed it and the queue is drained.
class QueueStreamActivity final : public camel::core::exec::StreamActivity {
  public:
    explicit QueueStreamActivity(::StreamQueue *queue) : queue_(queue) {
        GUARD(queue_ != nullptr, "A queue recipe names the queue it reads from.");
    }

    camel::core::exec::StreamAnswer resume() override {
        if (pending_) {
            pending_ = false;
        }
        if (ended_) {
            return camel::core::exec::StreamAnswer::End;
        }
        const ::StreamQueueAnswer answer = queue_->pull(cursor_, element_);
        if (answer == ::StreamQueueAnswer::Element) {
            pending_ = true;
            noteDelivered();
            return camel::core::exec::StreamAnswer::Element;
        }
        if (answer == ::StreamQueueAnswer::Pending) {
            return camel::core::exec::StreamAnswer::Pending;
        }
        ended_ = true;
        return camel::core::exec::StreamAnswer::End;
    }
    bool done() const override { return ended_ && !pending_; }
    bool delivered(slot_t &element) const override {
        if (!pending_) {
            return false;
        }
        element = element_;
        return true;
    }

  private:
    ::StreamQueue *queue_ = nullptr;
    std::size_t cursor_   = 0;
    slot_t element_       = NullSlot;
    bool pending_         = false;
    bool ended_           = false;
};

/// One consumption of a `Try` recipe: the child's elements, boxed into the fallible element type
/// when the child's elements are plain values, and a fault of the child turned into one failed
/// element at the position it reached. The fault boundary is open while the child is opened and
/// while each element is pulled, so a fault that reaches the child's own producer becomes the
/// boundary's error rather than the consumer's report.
class TryStreamActivity final : public camel::core::exec::StreamActivity {
  public:
    TryStreamActivity(
        const ::Stream *recipe, std::unique_ptr<camel::core::exec::StreamActivity> child)
        : recipe_(recipe), child_(std::move(child)), targetElem_(recipe->elemType()),
          boxesNormals_(recipe->boxesNormals()) {
        if (const ::Stream *body = recipe->child(); body != nullptr && body->isSequence()) {
            sourceElem_ = body->elemType();
        }
    }

    camel::core::exec::StreamAnswer resume() override {
        if (pending_) {
            pending_ = false;
        }
        if (ended_) {
            return camel::core::exec::StreamAnswer::End;
        }
        element_ = NullSlot;
        try {
            core::error::FaultIsolationScope boundary;
            for (;;) {
                if (child_ == nullptr) {
                    ended_ = true;
                    return camel::core::exec::StreamAnswer::End;
                }
                if (auto *sequence =
                        dynamic_cast<camel::core::exec::SequenceActivity *>(child_.get())) {
                    // A sequence child is read by position, the way the consumer's own sequence
                    // path reads it, and boxed here when the body's element was plain.
                    if (!sequence->nextIndex(at_)) {
                        ended_ = true;
                        return camel::core::exec::StreamAnswer::End;
                    }
                    auto *array = reinterpret_cast<::Array *>(sequence->recipe()->sequence());
                    requireFirstDimension(array);
                    slot_t value = loopRoundValue(array, at_, sourceElem_);
                    return deliver(value);
                }
                if (child_->done()) {
                    ended_ = true;
                    return camel::core::exec::StreamAnswer::End;
                }
                const camel::core::exec::StreamAnswer answer = child_->resume();
                if (answer == camel::core::exec::StreamAnswer::Fault) {
                    core::error::Diagnostic fault;
                    const bool hasFault = child_->fault(fault);
                    GUARD(
                        hasFault,
                        "A stream consumption answered Fault without the diagnostic it was "
                        "carrying.");
                    return fail(fault);
                }
                if (answer == camel::core::exec::StreamAnswer::Pending) {
                    return camel::core::exec::StreamAnswer::Pending;
                }
                if (std::unique_ptr<camel::core::exec::StreamActivity> handed =
                        child_->handover()) {
                    child_ = std::move(handed);
                    continue;
                }
                slot_t value = NullSlot;
                if (child_->delivered(value)) {
                    return deliver(value);
                }
                if (answer == camel::core::exec::StreamAnswer::End || child_->done()) {
                    ended_ = true;
                    return camel::core::exec::StreamAnswer::End;
                }
            }
        } catch (const core::error::Diagnostic &fault) {
            if (core::error::isIsolatedFault(fault)) {
                return fail(fault);
            }
            throw;
        }
    }
    bool done() const override { return ended_ && !pending_; }
    bool delivered(slot_t &element) const override {
        if (!pending_) {
            return false;
        }
        element = element_;
        return true;
    }
    bool endedWith(slot_t &value) const override {
        if (!done() || failed_ || child_ == nullptr) {
            return false;
        }
        return child_->endedWith(value);
    }

  private:
    camel::core::exec::StreamAnswer deliver(slot_t value) {
        if (boxesNormals_) {
            const auto *fallible =
                dynamic_cast<const ::camel::core::type::TupleType *>(targetElem_);
            GUARD(
                fallible != nullptr && fallible->isFallible(),
                "A stream fault boundary over a plain element names a fallible target type.");
            value = camel::core::rtdata::makeOkAt(std::source_location::current(), value, fallible);
        }
        element_ = value;
        pending_ = true;
        noteDelivered();
        return camel::core::exec::StreamAnswer::Element;
    }
    camel::core::exec::StreamAnswer fail(const core::error::Diagnostic &fault) {
        element_ = faultToExitError(fault);
        pending_ = true;
        ended_   = true;
        failed_  = true;
        noteDelivered();
        return camel::core::exec::StreamAnswer::Element;
    }

    const ::Stream *recipe_ = nullptr;
    std::unique_ptr<camel::core::exec::StreamActivity> child_;
    const camel::core::type::Type *targetElem_ = nullptr;
    const camel::core::type::Type *sourceElem_ = nullptr;
    bool boxesNormals_                         = false;
    slot_t element_                            = NullSlot;
    std::size_t at_                            = 0;
    bool pending_                              = false;
    bool ended_                                = false;
    bool failed_                               = false;
};

/// Opens one consumption of any stream recipe: a sequence or failed recipe directly, a fault
/// boundary's recipe over its child, and a region or join through the back end's installed opener.
/// The `Try` child is opened inside the boundary, so a value captured by the child keeps the
/// depth that says whose activation it belongs to.
inline std::unique_ptr<camel::core::exec::StreamActivity>
openStreamActivity(const ::Stream &recipe) {
    switch (recipe.form()) {
    case ::Stream::Form::Sequence:
        return std::make_unique<camel::core::exec::SequenceActivity>(
            const_cast<::Stream *>(&recipe));
    case ::Stream::Form::Failed:
        return std::make_unique<FailedStreamActivity>(recipe.failedElement());
    case ::Stream::Form::Queue:
        return std::make_unique<QueueStreamActivity>(recipe.queue());
    case ::Stream::Form::Try: {
        try {
            core::error::FaultIsolationScope boundary;
            if (recipe.child() == nullptr) {
                return nullptr;
            }
            std::unique_ptr<camel::core::exec::StreamActivity> child =
                openStreamActivity(*recipe.child());
            if (child == nullptr) {
                return nullptr;
            }
            return std::make_unique<TryStreamActivity>(&recipe, std::move(child));
        } catch (const core::error::Diagnostic &fault) {
            if (!core::error::isIsolatedFault(fault)) {
                throw;
            }
            return std::make_unique<FailedStreamActivity>(faultToExitError(fault));
        }
    }
    case ::Stream::Form::Region:
    case ::Stream::Form::Join: {
        const camel::core::exec::RegionOpener opener = camel::core::exec::regionOpener();
        if (opener == nullptr) {
            return nullptr;
        }
        return wrapProducerActivity(recipe, opener(recipe));
    }
    }
    return nullptr;
}

} // namespace camel::execute