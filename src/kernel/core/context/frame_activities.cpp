// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/frame_activities.h"

#include <unordered_map>
#include <utility>
#include <vector>

#include "camel/core/context/frame.h"

namespace camel::core::context {

namespace {

/// The table of one frame: dense, subscripts are the places the plan gave the stream loops, and a
/// loop that reads nothing leaves a hole rather than shifting its neighbours.
using Table = std::vector<std::unique_ptr<camel::core::exec::StreamActivity>>;

std::unordered_map<const Frame *, Table> &tables() {
    static std::unordered_map<const Frame *, Table> tables_;
    return tables_;
}

} // namespace

void FrameActivities::open(
    const Frame *frame, std::size_t place,
    std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    Table &table = tables()[frame];
    if (table.size() <= place) {
        table.resize(place + 1);
    }
    table[place] = std::move(activity);
}

camel::core::exec::StreamActivity *FrameActivities::at(const Frame *frame, std::size_t place) {
    auto &all = tables();
    auto it   = all.find(frame);
    if (it == all.end() || place >= it->second.size()) {
        return nullptr;
    }
    return it->second[place].get();
}

void FrameActivities::replace(
    const Frame *frame, std::size_t place,
    std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    Table &table = tables()[frame];
    if (table.size() <= place) {
        table.resize(place + 1);
    }
    table[place] = std::move(activity);
}

void FrameActivities::close(const Frame *frame, std::size_t place) {
    auto &all = tables();
    auto it   = all.find(frame);
    if (it == all.end() || place >= it->second.size()) {
        return;
    }
    it->second[place].reset();
}

void FrameActivities::releaseAll(const Frame *frame) {
    auto &all = tables();
    // A frame that never opened a loop leaves here with a size check: the pools call this for
    // every frame they take back.
    if (all.empty()) {
        return;
    }
    all.erase(frame);
}

void FrameActivities::clear() {
    // The table is taken out of the way before any of it is destroyed: an activity holds the frame
    // its walk stopped in, and freeing that frame drops the frame's entry (`ActiveFrameStore`'s
    // destructor and `release`). Erasing into a table that is being destroyed is what the failure
    // path did at exit, so the entries are moved out first and the erases that follow reach the
    // table that is still here.
    std::unordered_map<const Frame *, Table> taken = std::move(tables());
    tables().clear();
    taken.clear();
}

} // namespace camel::core::context