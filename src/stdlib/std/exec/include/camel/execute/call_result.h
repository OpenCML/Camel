// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one place a call's result is settled at its return.
 *
 * A call whose result type is void and that no reader uses leaves no value behind, whatever its
 * callee's exit carries: the callee may answer a value a caller in void position drops
 * (`acceptsAsResult`). The plan decides both facts once, when it is built, and every back end
 * passes that answer here; no back end asks the type or the readers again at each call, and none
 * carries its own drop rule.
 *
 * A counted value the callee hands back carries its reference on the word. The plan's rows name
 * the values of the caller's graph, and a void call's result is not one of them, so the rows do
 * not return a reference the caller's result slot would not hold. The call's return is the one
 * place that still has the value and the caller to return it to: a dropped result gives its one
 * reference back here, and a result the caller keeps is stored in its result slot as it stands.
 *
 * The two endings hand a result over the same way:
 *
 * - A graph's end (`applySlotRowsAtEnd`): the Return row moves the word and the reference its slot
 *   held out of the callee's slot together (`Frame::takeSlot`), so the caller's result slot takes
 *   the word as it stands; a counted constant's Copy leaves the holder's own reference and the
 *   word carries one of the caller's. A result the call drops gives that one reference back
 *   here.
 * - A callable answered by its own code (a native or foreign entry): the value comes with its
 *   reference, which the caller's slot owns; a dropped result gives that reference back here.
 */

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/slot_contract.h"
#include "camel/core/rtdata/view.h"

#include <cstdint>

namespace camel::execute {

/// Ends a call at its return. `result` is the value the callee handed back and
/// `resultIsDropped` is the plan's precomputed answer that the call's result type is void and
/// nothing reads it. A dropped result leaves the empty slot; a counted value it names returns one
/// reference to the count, and a view is not a counted value. `frame` is the caller's activation,
/// or null when there is no frame to count into (a compile-time evaluation that only drops the
/// value).
inline slot_t finishCallResult(
    slot_t result, const bool resultIsDropped,
    camel::core::context::Frame *frame = nullptr) noexcept {
    if (!resultIsDropped) {
        return result;
    }
    if (result != NullSlot && result != DeadSlot && frame != nullptr) {
        const auto content = camel::core::rtdata::contentOfSlot(result);
        const bool isView  = camel::core::rtdata::isViewPointer(
            reinterpret_cast<void *>(static_cast<uintptr_t>(result)));
        if (content.form == camel::core::rtdata::SlotContent::Form::Object && !isView) {
            auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(result);
            if (object != nullptr) {
                if (frame->holdsCounts()) {
                    camel::core::rtdata::giveBackTracedCount(object);
                } else {
                    camel::core::rtdata::giveBackCountNow(object);
                }
            }
        }
    }
    return NullSlot;
}

} // namespace camel::execute
