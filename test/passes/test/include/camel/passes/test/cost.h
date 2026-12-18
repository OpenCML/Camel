// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/runtime/writings.h"

namespace camel::test {

/// The cost a test pass extracts by: one per selected node. It is written here because the kernel
/// keeps no cost of its own any more: the price of a node is the judgement of the library that asks
/// for the extraction, and a test module that wants "a writing costs its size" says so itself. The
/// engine sums the prices of the selected nodes, each once.
class NodeCountCost final : public camel::runtime::CostModel {
  public:
    double nodeCost(const camel::runtime::CostContext &, camel::runtime::gc_node_ref_t)
        const override {
        return 1.0;
    }
};

} // namespace camel::test