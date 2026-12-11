// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/exec/stream_activity.h"

namespace camel::core::exec {

StreamActivity::~StreamActivity() = default;

namespace {

/// The installed region opener. A function-local static, so an installation and a read may come in
/// either order without a static-initialization order to worry about; the module installs it once
/// while it loads, before any program runs, so the plain pointer needs no atomic of its own.
RegionOpener &installedRegionOpener() {
    static RegionOpener opener = nullptr;
    return opener;
}

} // namespace

void setRegionOpener(RegionOpener opener) { installedRegionOpener() = opener; }

RegionOpener regionOpener() { return installedRegionOpener(); }

} // namespace camel::core::exec