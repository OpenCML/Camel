// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "camel/core/exec/stream_activity.h"

namespace camel::execute {

/// The activities one run holds. A value is a recipe and an activation belongs to the place that
/// pulls it, so the run keeps them here rather than in the value: a copy of a value starts nothing,
/// and two consumers driving one value drive two activities.
///
/// The activities themselves live in the kernel (camel/core/exec/stream_activity.h) because the
/// frame that opens one holds it, and the frame is the kernel's.
class StreamRuntime {
  public:
    /// Takes an activity the run now holds, and answers it so the caller can drive it.
    camel::core::exec::StreamActivity &
    open(std::unique_ptr<camel::core::exec::StreamActivity> activity);
    /// How many activities this run holds.
    std::size_t size() const { return activities_.size(); }

  private:
    std::vector<std::unique_ptr<camel::core::exec::StreamActivity>> activities_;
};

} // namespace camel::execute