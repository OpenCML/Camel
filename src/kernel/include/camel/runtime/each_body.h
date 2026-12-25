// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The structural question an EACH answers about its body. The derivative asks it to tell a
 * repetition that hands out its element itself (the identity: its array cotangent is the space's
 * cotangent) from one that computes in its body (no derivative rule yet, refused by the call that
 * reads the stream). It is asked structurally, of the regions and the result port, never of a
 * function's name.
 */

#pragma once

#include "camel/graph/graph_view.h"

#include <algorithm>
#include <span>

namespace camel::runtime::each_body_detail {
inline bool isElement(const camel::graph::GraphView &view, camel::graph::NodeRef each) {
    if (view.kindOf(each) != camel::graph::NodeKind::Each) {
        return false;
    }
    bool found = false;
    for (const camel::graph::RegionId region : view.regionsOwnedBy(each)) {
        const camel::graph::RegionRecord record = view.region(region);
        if (record.kind != camel::graph::RegionKind::EachBody) {
            continue;
        }
        if (found) {
            return false;
        }
        found = true;
        if (record.result == camel::graph::kNoNode ||
            view.kindOf(record.result) != camel::graph::NodeKind::Port) {
            return false;
        }
        const std::span<const camel::graph::NodeRef> parameters = view.regionParameters(region);
        if (std::find(parameters.begin(), parameters.end(), record.result) == parameters.end()) {
            return false;
        }
    }
    return found;
}
} // namespace camel::runtime::each_body_detail

namespace camel::runtime {
/// Whether an EACH's body is the element itself: its one region hands its own element port back.
inline bool eachIsTheElement(const camel::graph::GraphView &view, camel::graph::NodeRef each) {
    return each_body_detail::isElement(view, each);
}

/// Whether the graph reads a space with an EACH whose body computes (anything but handing out the
/// element).
inline bool hasComputedEach(const camel::graph::GraphView &view) {
    for (camel::graph::NodeRef ref = 0; ref < view.nodeSlotCount(); ++ref) {
        if (view.kindOf(ref) == camel::graph::NodeKind::Each && !eachIsTheElement(view, ref)) {
            return true;
        }
    }
    return false;
}
} // namespace camel::runtime
