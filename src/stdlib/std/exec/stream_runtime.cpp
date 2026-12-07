// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/stream_runtime.h"

#include <utility>

namespace camel::execute {

StreamActivity::~StreamActivity() = default;

StreamActivity &StreamRuntime::open(std::unique_ptr<StreamActivity> activity) {
    activities_.push_back(std::move(activity));
    return *activities_.back();
}

} // namespace camel::execute