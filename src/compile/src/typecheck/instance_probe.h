// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Counting aid for the generic-instance read probes: the node-id ranges of the copies the type
 * checker makes for instance bodies in the declaration tree (zero diagnosis, no behaviour). A
 * read point of the graph builder asks whether a node it reads a record for stands inside such a
 * copy, so a run reports how many instance-body records were read from the tree. The table and
 * its accessor replace this walk when the records are carried by the instance table.
 */

#pragma once

#include <vector>

#include "camel/compile/gct/tree.h"

namespace camel::compile::typecheck {

struct InstanceCopyRange {
    const gct::Tree *tree   = nullptr;
    gct::Tree::NodeId begin = 0;
    gct::Tree::NodeId end   = 0;
};

inline std::vector<InstanceCopyRange> &instanceCopyRanges() {
    static thread_local std::vector<InstanceCopyRange> ranges;
    return ranges;
}

inline void
noteInstanceCopyRange(const gct::Tree *tree, gct::Tree::NodeId begin, gct::Tree::NodeId end) {
    if (tree != nullptr && begin < end) {
        instanceCopyRanges().push_back({tree, begin, end});
    }
}

inline bool insideInstanceCopy(const gct::Tree *tree, gct::Tree::NodeId id) {
    if (tree == nullptr || id == gct::Tree::kInvalidNodeId) {
        return false;
    }
    for (const InstanceCopyRange &range : instanceCopyRanges()) {
        if (range.tree == tree && id >= range.begin && id < range.end) {
            return true;
        }
    }
    return false;
}

inline bool insideInstanceCopy(const gct::Node *node) {
    if (node == nullptr) {
        return false;
    }
    const gct::Tree *tree = gct::Tree::of(node);
    return tree != nullptr && insideInstanceCopy(tree, tree->idOf(node));
}

/// Where one node of a copy had its record written, for the read probes of the graph builder: in
/// the declaration tree's own typed table or in the checker's private overlay (the nodes of a
/// static form inside the instance body).
struct InstanceRecordPlace {
    const gct::Tree *tree = nullptr;
    gct::Tree::NodeId id  = 0;
    bool inTree           = false;
    bool inOverlay        = false;
};

inline std::vector<InstanceRecordPlace> &instanceRecordPlaces() {
    static thread_local std::vector<InstanceRecordPlace> places;
    return places;
}

inline void
noteInstanceRecordPlace(const gct::Tree *tree, gct::Tree::NodeId id, bool inTree, bool inOverlay) {
    if (tree != nullptr && id != gct::Tree::kInvalidNodeId && (inTree || inOverlay)) {
        instanceRecordPlaces().push_back({tree, id, inTree, inOverlay});
    }
}

inline bool instanceRecordInOverlay(const gct::Tree *tree, gct::Tree::NodeId id) {
    for (const InstanceRecordPlace &place : instanceRecordPlaces()) {
        if (place.tree == tree && place.id == id) {
            return place.inOverlay;
        }
    }
    return false;
}

} // namespace camel::compile::typecheck