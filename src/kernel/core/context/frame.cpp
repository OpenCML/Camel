// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/frame.h"

#include "camel/core/error/runtime.h"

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

void throwFramePoolExhausted(const camel::runtime::FrameLayout *layout, size_t poolBytes) {
    camel::core::error::throwRuntimeFault(
        camel::core::error::RuntimeDiag::MaxRecursionDepthExceeded,
        layout ? layout->name : std::string("?"),
        std::format(
            "the frames of the open calls fill the {} KiB frame pool before the limit is reached",
            poolBytes / 1024));
}

} // namespace camel::core::context
