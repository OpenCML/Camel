// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/frame.h"

#include "camel/core/error/fault_state.h"
#include "camel/core/error/runtime.h"
#include "camel/core/rtdata/slot_contract.h"

#include <format>
#include <ostream>

using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;

namespace camel::core::context {

Frame::~Frame() { clearFaultState(); }

void Frame::clearFaultState() noexcept {
    if (layout_ == nullptr) {
        return;
    }
    auto *&slot = *faultStateSlot();
    if (slot != nullptr) {
        delete static_cast<camel::core::error::FaultState *>(slot);
        slot = nullptr;
    }
}

camel::core::error::FaultState *Frame::ensureFaultState() {
    if (layout_ == nullptr) {
        GUARD(false, "A frame without a runtime graph cannot hold a fault.");
    }
    if (auto *state = faultState(); state != nullptr) {
        return state;
    }
    auto *state       = new camel::core::error::FaultState();
    *faultStateSlot() = state;
    return state;
}

void Frame::copyFaultStateFrom(const Frame &source) {
    if (this == &source) {
        return;
    }
    clearFaultState();
    if (layout_ == nullptr || source.layout_ == nullptr) {
        return;
    }
    if (const auto *state = source.faultState(); state != nullptr) {
        *faultStateSlot() = new camel::core::error::FaultState(*state);
    }
}

} // namespace camel::core::context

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

void throwFramePoolExhausted(const camel::runtime::FrameLayout *layout, size_t poolBytes) {
    camel::core::error::throwRuntimeFault(
        camel::core::error::RuntimeDiag::MaxRecursionDepthExceeded,
        layout ? layout->name : std::string("?"),
        std::format(
            "the frames of the open calls fill the {} KiB frame pool before the limit is reached",
            poolBytes / 1024));
}

void throwMisplacedFrameValue(
    std::string_view graphName, size_t slotIndex, slot_t value, const type::Type *type,
    const std::source_location &site) {
    rtdata::refuseSlot(
        value,
        type,
        std::format("a dynamic slot of frame '{}' (slot {})", graphName, slotIndex),
        site);
}

} // namespace camel::core::context
