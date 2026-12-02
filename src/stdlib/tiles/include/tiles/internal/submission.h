// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Native pending results and the queue boundary of a compiled device region.

#pragma once
#include "tiles/device.h"

#include <memory>
#include <vector>

namespace camel::tiles {
struct SubmittedProgram {
    std::vector<std::shared_ptr<DeviceValue>> outputs;
    // Required even when outputs is empty: faults are an execution obligation.
    std::shared_ptr<DeviceCompletion> completion;
};
SubmittedProgram submitProgram(std::shared_ptr<const Program> program);
// Publish the retained outputs of a region. Checked language faults are observed
// before returning to the scheduler.
std::vector<std::shared_ptr<DeviceValue>>
executeRegionResident(std::shared_ptr<const Program> program);
} // namespace camel::tiles
