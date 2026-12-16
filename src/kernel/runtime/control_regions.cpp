// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The control-region reader (camel/runtime/control_regions.h). The tree is the fact
 * `core.controlRegions` and is built there; this file only binds a graph's tree and the view the
 * tree was made from.
 */

#include "camel/runtime/control_regions.h"

#include "camel/runtime/graph.h"

#include <stdexcept>
#include <string>

namespace camel::runtime {

ControlRegions::ControlRegions(const camel::graph::Graph &graph) : view_(&graph.view()) {
    // The tree lives in the store that holds this graph: the context's for a frozen graph, the
    // framework's own for a draft. Either way it is the one fact, not a tree computed here.
    camel::facts::Store *store = camel::facts::storeHolding(graph);
    if (store == nullptr) {
        // No store holds the graph: there is nothing that could answer, and answering anyway would
        // be a tree nobody keeps (facts.h: a reader that finds nothing reports a red).
        throw std::logic_error(
            "core.controlRegions: no fact store holds graph '" + std::string(graph.view().name()) +
            "', so it has no tree to read");
    }
    tree_ = camel::facts::controlRegionsOf(*store, graph);
    if (!tree_) {
        // The fact layer has no tree for a graph it was handed: that is a defect in the kind, not
        // a state to guess an answer for (facts.h: a kind's compute answers, or says nothing).
        throw std::logic_error("core.controlRegions has no tree for the graph it was asked about");
    }
}

} // namespace camel::runtime