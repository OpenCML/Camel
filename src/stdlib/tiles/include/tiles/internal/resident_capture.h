// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Reuse a demanded resident input when an outlined graph captures the same array.

#pragma once

#include "camel/core/oper_id.h"
#include "tiles/internal/resident_flow.h"

namespace camel::runtime {
class RuntimeGraphDraftSession;
}

namespace camel::tiles {

std::optional<std::vector<BlockObservation>> reuseResidentCaptures(
    runtime::RuntimeGraphDraftSession &session, const runtime::Program &preview,
    const runtime::GCGraph &root, core::OperId retain);

} // namespace camel::tiles
