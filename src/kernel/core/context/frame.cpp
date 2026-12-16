// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/frame.h"

#include "camel/core/error/runtime.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/runtime/exec_plan.h"

#include <format>
#include <ostream>

using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;

namespace camel::core::context {

/// The graph's name is read by the frame's two debug log lines, by the frame printer, and by the
/// virtual machine's fault, recursion-limit and stack-exhaustion paths -- none of them per
/// dispatch -- so it is defined here rather than in the class. It reads the frame's record
/// (camel/core/frame_layout.h): no caller of this file's header needs the graph's definition.
const std::string &Frame::graphName() const {
    GUARD(layout_ != nullptr, "Runtime frame has no runtime graph name.");
    return layout_->name;
}

/// The frame's slots as the JIT's fault dump prints them: no instruction reaches this body, so it
/// is defined here rather than in the class -- an edit to it then rebuilds this unit, not every
/// unit that includes the class definition.
void Frame::printSlotsTo(std::ostream &os) const {
    os << "frame <" << (graph() != nullptr ? graphName() : "(null)") << "> at "
       << mm::formatAddress(this, true) << ":\n";
    for (size_t i = 1; i < dynamicAreaType_->size(); ++i) {
        slot_t s      = dynamicArea_[i];
        type::Type *t = runtimeDataLayout()->typeAt(i);
        os << "  [" << i << "] ";
        rtdata::printSlotSafe(os, s, t);
        os << "\n";
    }
}

/// The slots a frame still holds when it leaves before the plan's last-use rows ran. The plan names
/// them (`frameHeldSlots`); a slot a final give-back emptied is skipped. The plan is already built
/// for every frame that can be running; a frame with no plan yet holds nothing this step knows
/// about.
void Frame::releaseHeldCounts() noexcept {
    if (!holdsCounts() || layout_ == nullptr || dynamicAreaType_ == nullptr ||
        layout_->execPlan.load(std::memory_order_acquire) == nullptr) {
        return;
    }
    const camel::runtime::ExecPlan &plan = camel::runtime::execPlanAtVersion(*layout_);
    const size_t slots                   = dynamicAreaType_->size();
    for (const camel::runtime::gc_data_idx_t slot : plan.frameHeldSlots()) {
        if (slot <= 0 || static_cast<size_t>(slot) >= slots) {
            continue;
        }
        const slot_t value = dynamicArea_[static_cast<size_t>(slot)];
        if (value == NullSlot || value == DeadSlot || value == mm::kDebugUninitializedSlot) {
            dynamicArea_[static_cast<size_t>(slot)] = NullSlot;
            continue;
        }
        auto *object                            = rtdata::fromSlot<rtdata::Object *>(value);
        dynamicArea_[static_cast<size_t>(slot)] = NullSlot;
        if (object != nullptr) {
            camel::core::rtdata::giveBackTracedCount(object);
        }
    }
}

void throwFramePoolExhausted(const camel::runtime::FrameLayout *layout, size_t poolBytes) {
    camel::core::error::throwRuntimeFault(
        camel::core::error::RuntimeDiag::MaxRecursionDepthExceeded,
        layout ? layout->name : std::string("?"),
        std::format(
            "the frames of the open calls fill the {} KiB frame pool before the limit is reached",
            poolBytes / 1024));
}

} // namespace camel::core::context
