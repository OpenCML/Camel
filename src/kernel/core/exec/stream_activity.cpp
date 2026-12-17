// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/exec/stream_activity.h"

namespace camel::core::exec {

StreamActivity::~StreamActivity() = default;

namespace {

/// The installed region opener: one value per thread, because the loop that opens a consumption
/// asks for it without being handed a run (`camel/execute/loop_frame.h`, `openStreamConsumption`),
/// and the back end that runs the loop is the one on that thread. A back end that hands work to
/// another executor (the parallel scheduler's hosted interpreter) runs that executor on a worker
/// beside its own steps; a process-wide slot would let the one that installed last answer for the
/// other, while a thread's own installation is the back end that is actually opening the region.
thread_local RegionOpener installedRegionOpener = nullptr;

} // namespace

void setRegionOpener(RegionOpener opener) { installedRegionOpener = opener; }

RegionOpener regionOpener() { return installedRegionOpener; }

} // namespace camel::core::exec