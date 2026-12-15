// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/exec/stream_activity.h"

#include <atomic>

namespace camel::core::exec {

StreamActivity::~StreamActivity() = default;

namespace {

/// The installed region opener: one value for the process, because the loop that opens a
/// consumption asks for it without being handed a run (`camel/execute/loop_frame.h`,
/// `openStreamConsumption`), and every back end that opens one installs its own at the event that
/// opens it rather than once while a module loads. A back end whose bodies run on a pool therefore
/// reaches this installation from every worker at once, and the value it writes is the same one, so
/// the storage is an atomic and not a plain pointer: an 8-byte store racing another store is what
/// the memory model calls a data race, whatever both stores write.
std::atomic<RegionOpener> &installedRegionOpener() {
    static std::atomic<RegionOpener> opener = nullptr;
    return opener;
}

} // namespace

void setRegionOpener(RegionOpener opener) {
    // Relaxed: the slot publishes a function address and no data beside it, so an installing
    // thread reads back its own store by program order, and a reader that takes another back end's
    // answer takes a whole address rather than a torn one.
    installedRegionOpener().store(opener, std::memory_order_relaxed);
}

RegionOpener regionOpener() { return installedRegionOpener().load(std::memory_order_relaxed); }

} // namespace camel::core::exec