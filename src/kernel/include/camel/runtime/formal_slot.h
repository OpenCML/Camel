// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/slot.h"
#include "camel/runtime/node_kind.h"

namespace camel::runtime {

/// The one rule for writing a formal slot: the word a caller holds is narrowed to the encoding the
/// slot's declaration names, so one value has one code whichever back end writes it
/// (narrowSlotByType, camel/core/rtdata/base.h). Every back end asks this function rather than
/// naming the encoding for itself.
inline slot_t formalSlotValue(camel::core::type::TypeCode declared, slot_t raw) noexcept {
    return camel::core::rtdata::narrowSlotByType(declared, raw);
}

} // namespace camel::runtime