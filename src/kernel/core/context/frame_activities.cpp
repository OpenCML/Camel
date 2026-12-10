// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/frame_activities.h"

#include <unordered_map>
#include <utility>
#include <vector>

#include "camel/core/context/frame.h"

namespace camel::core::context {

namespace {

/// The tables, one per frame that has opened anything. A frame with no open loop is not in here:
/// the entry appears at the first `open` and goes at `releaseAll`, so a run whose loops are all
/// arrays never touches this map.
using Table = std::vector<std::unique_ptr<camel::core::exec::StreamActivity>>;

std::unordered_map<const Frame *, Table> &tables() {
    static std::unordered_map<const Frame *, Table> tables_;
    return tables_;
}

} // namespace

std::size_t FrameActivities::open(
    const Frame *frame, std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    Table &table = tables()[frame];
    table.push_back(std::move(activity));
    return table.size() - 1;
}

camel::core::exec::StreamActivity *FrameActivities::at(const Frame *frame, std::size_t index) {
    auto &all = tables();
    auto it   = all.find(frame);
    if (it == all.end() || index >= it->second.size()) {
        return nullptr;
    }
    return it->second[index].get();
}

void FrameActivities::close(const Frame *frame, std::size_t index) {
    auto &all = tables();
    auto it   = all.find(frame);
    if (it == all.end() || index >= it->second.size()) {
        return;
    }
    it->second[index].reset();
}

void FrameActivities::releaseAll(const Frame *frame) { tables().erase(frame); }

} // namespace camel::core::context