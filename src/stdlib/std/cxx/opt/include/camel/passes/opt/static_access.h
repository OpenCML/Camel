// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The optimizer's static-access fold, for a pass that has to see a constant before it matches.
 *
 * `std::cxx::fold` folds a member read on a constant into the constant it reads
 * (`memberReadOf`, `src/kernel/include/camel/runtime/node_operator.h#memberReadOf`). The rewrite
 * engine needs the same fold earlier than the optimizer would run it: a rule asks
 * `graph::is_constant(w)`, and a weight that reached the body as a struct field reads `m.w` -- an
 * access node, not a constant -- until that fold runs. There is one implementation of the fold
 * (`generic.cpp`), exported here, so the rewrite engine and `std::cxx::fold` cannot drift into two
 * readings of what a static access is.
 */

#pragma once

#include <cstddef>

#include "camel/runtime/draft_fwd.h"

namespace camel::passes::opt {

/// Replaces the member read `id` performs on a constant tuple or struct by the element's value,
/// when the element is one the graph may hold as a constant: no value at all (`holdsNoValue`) and a
/// value above `constantBudget` are left as the read. The budget is the pass's `constant_budget`
/// (`config.h`), the same number `std::cxx::fold` uses, so a value one pass keeps as a constant is a
/// value the other keeps too. Answers whether it folded the read.
bool foldStaticAccess(
    camel::runtime::GraphTransaction &transaction, camel::runtime::gc_node_ref_t id,
    size_t constantBudget);

} // namespace camel::passes::opt