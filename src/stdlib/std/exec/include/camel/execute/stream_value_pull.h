// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One pull of a stream value that is a function value. `T..` has two encodings, and this is the
 * one whose elements are made by calling the value: the answer is `(element, rest)?`, so `null` is
 * the end of the stream and the rest names what the next pull reads. Calling a value is running a
 * graph, and running a graph is a back end's work: the interface is this header's and the answer is
 * the module's, the way the region opener's is (camel/core/exec/stream_activity.h).
 */

#pragma once

#include "camel/core/exec/stream_activity.h"
#include "camel/core/rtdata/aggregate.h"
#include "camel/core/rtdata/tagged.h"

namespace camel::execute {

/// One pull of a stream value that is a function value: the value's answer to one call of it.
using StreamValuePull = slot_t (*)(slot_t value);

/// The slot. One instance for the whole program, because the answer must not be per translation
/// unit: the reference executor installs its own beside the region opener, and a back end that
/// cannot run a graph leaves the slot empty, so a loop over such a value is refused where it is
/// written rather than read as a stream that ended.
inline StreamValuePull &streamValuePullSlot() {
    static StreamValuePull pull = nullptr;
    return pull;
}

inline void setStreamValuePull(StreamValuePull pull) { streamValuePullSlot() = pull; }
inline StreamValuePull streamValuePull() { return streamValuePullSlot(); }

/// One consumption of a stream value that is a function value: the value this consumption has not
/// read yet, and the element its last pull handed out. Two consumers of one value each start at the
/// value itself and each pull is one call, so nothing they read is shared (design principles 5.4:
/// the value is a recipe, and the state of a consumption is its reader's).
class CalledStreamActivity final : public camel::core::exec::StreamActivity {
  public:
    CalledStreamActivity(StreamValuePull pull, slot_t value) : pull_(pull), value_(value) {}

    void resume() override {
        if (done_ || pending_) {
            return;
        }
        const slot_t answer = pull_(value_);
        if (camel::core::rtdata::isNullValue(answer)) {
            done_ = true;
            return;
        }
        // The answer is `(element, rest)`: the element this pull is for, and the value the next
        // pull reads.
        auto *pair = camel::core::rtdata::fromSlot<::Tuple *>(
            camel::core::rtdata::nullablePayload(answer));
        element_ = pair->get<slot_t>(0);
        value_   = pair->get<slot_t>(1);
        pending_ = true;
    }

    /// The run has reached the end when a call answered nothing and no element is waiting.
    bool done() const override { return done_ && !pending_; }

    /// The element this pull made, handed out once: the next pull starts from where the answer's
    /// second component says.
    bool delivered(slot_t &element) const override {
        if (!pending_) {
            return false;
        }
        element  = element_;
        pending_ = false;
        return true;
    }

  private:
    StreamValuePull pull_;
    slot_t value_         = NullSlot;
    slot_t element_       = NullSlot;
    bool done_            = false;
    mutable bool pending_ = false;
};

} // namespace camel::execute