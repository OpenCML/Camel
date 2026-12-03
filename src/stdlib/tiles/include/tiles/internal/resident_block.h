// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Bind ordinary Arrays to existing native Tiles storage and completion tokens.

#pragma once

#include "tiles/device.h"

class Array;

namespace camel::tiles {

/// Metadata-only lookup. A foreign device block is refused before any host data access.
std::shared_ptr<DeviceValue> borrowResidentBlock(const Array &array);
slot_t residentArrayValue(core::type::Type *type, const std::shared_ptr<DeviceValue> &value);

/// Poll entries retired by Block finalizers, outside the allocator and registry locks.
void pollRetiredBlocks() noexcept;

} // namespace camel::tiles
