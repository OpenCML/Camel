// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/runtime/draft_types.h"
#include "camel/utils/assert.h"

#include <vector>

namespace camel::runtime {

/// The node a source graph's node is in the copy, given the map the copy built from source to
/// cloned ids. A node that names nothing stays nothing; a missing entry is an internal error, not
/// a value a caller can receive.
inline gc_node_ref_t
remapNodeRef(gc_node_ref_t sourceRef, const std::vector<gc_node_ref_t> &mapping) {
    if (sourceRef == kInvalidNodeRef) {
        return kInvalidNodeRef;
    }
    ASSERT(
        sourceRef < mapping.size(),
        "A graph copy encountered an out-of-range source node reference.");
    const gc_node_ref_t mapped = mapping[sourceRef];
    ASSERT(
        mapped != kInvalidNodeRef,
        "A graph copy encountered an unmapped source node reference.");
    return mapped;
}

} // namespace camel::runtime