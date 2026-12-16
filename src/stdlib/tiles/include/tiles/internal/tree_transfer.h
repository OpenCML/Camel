// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Type-directed transfers preserve struct declarations and tuple nesting.

#pragma once
#include "camel/execute/executor.h"
#include "tiles/program.h"
#include <cstddef>
#include <span>
#include <string_view>

namespace camel::tiles {
core::type::Type *transferTreeType(core::type::Type *type, bool upload);
core::type::Type *blockResidentType(core::type::Type *type);
core::type::Type *blockDownloadType(core::type::Type *type);
slot_t transferTree(ArgsView &norm, bool upload);
slot_t transferTree(core::type::Type *type, slot_t value, bool upload);
slot_t transferHostTree(ArgsView &norm, bool upload);
// The public `T => T` form of an upload: arrays keep their ordinary type and carry the device
// block, scalars stay host values. The internal transfer form keeps the resident wrappers.
slot_t transferHostResultTree(core::type::Type *type, slot_t value, bool upload);
slot_t transferBlockTree(core::type::Type *type, slot_t value, bool upload, bool useCuda);
slot_t wrapDevice(std::shared_ptr<DeviceValue> value);
struct HostLeafSnapshot {
    Shape shape;
    DType dtype;
    std::vector<std::byte> bytes;
};
HostLeafSnapshot snapshotHostLeaf(core::type::Type *type, slot_t value, std::string_view op);
// What one downloaded leaf became: the host value of the element type the leaf says it holds. A
// caller that already has the bytes -- a resident leaf, or a check -- reaches the same readback
// this way, without a device in the path.
slot_t hostLeafValue(
    core::type::Type *type, const Shape &shape, DType dtype, std::span<const std::byte> data);
} // namespace camel::tiles
