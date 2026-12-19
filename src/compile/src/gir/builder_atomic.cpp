// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The `atomic` blocks of a program (design concurrency, layer 4): what each one locks, and what
 * it is refused for.
 *
 * A block is a region of the body it is written in (builder.cpp#visitExecNode opens it); what it
 * touches is read by the program's effect analysis (effect_analysis.cpp#settleAtomicBlock), after
 * the bodies are measured, because a call inside it reaches what its callee settled at. The
 * reading is the one every footprint takes (`BodyReach`): an operator's declaration, a callee's
 * signature, the signature of a function value.
 *
 * Without a list the block locks everything it touches. With a list it locks exactly the listed
 * resources: a listed one nothing touches is a warning, and an `exclusive` resource that is touched
 * and not listed is an error, because that resource must not interleave with another round whatever
 * the list says. An operator with no effect record in the block is an error: what it touches is not
 * known, and the block is not given a guess.
 */

#include "builder.h"
#include "builder_helpers.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/core/operator_table.h"
#include "camel/runtime/atomic_region.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace std;
using namespace camel::core::type;

namespace sem = camel::core::sem;

namespace camel::compile::gir {

void Builder::checkAtomicBlocks() {
    for (AtomicBlock &block : atomicBlocks_) {
        if (block.unit != currentUnit() || block.region == 0) {
            continue;
        }
        // A body that did not build is not one this check can read; its error is reported already.
        const bool built = std::any_of(
            currentUnit()->builtBodies.begin(),
            currentUnit()->builtBodies.end(),
            [&](const compile_graph_ptr_t &body) { return body == block.graph; });
        if (!built) {
            continue;
        }
        effects().withHost(*this).settleAtomicBlock(block);
        block.region = 0; // settled: a later module's pass over the list leaves it alone
    }
}


} // namespace camel::compile::gir
