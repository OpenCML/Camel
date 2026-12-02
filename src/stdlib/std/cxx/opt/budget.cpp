// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "budget.h"

namespace camel::execute {

GrowthBudget growthBudgetOf(const PassArgs &args, std::string passName) {
    GrowthBudget budget;
    // `getInt` answers the declaration's default when the pipeline wrote no word: the arguments
    // carry every parameter of the pass's `with` list, the written ones and the ones that fell back
    // to their default (params.h, `names`), so the number the declaration gives is what this reads.
    // That is why no constant stands behind `growth_budget` in C++: a second one would be a second
    // source of one fact, and a declaration raised to a larger budget would leave this side
    // spending the old number with nothing to show it (see config.h, GrowthBudget).
    const int64_t nodes = args.getInt("growth_budget");
    budget.nodes        = nodes < 0 ? 0 : static_cast<size_t>(nodes);
    budget.written      = args.given("growth_budget");
    budget.passName     = std::move(passName);
    return budget;
}

} // namespace camel::execute
