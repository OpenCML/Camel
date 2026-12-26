// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `test::leak_count`: keeps one share of a value the heap made and never gives it back. The value
 * is a tuple the pass takes from the value heap (`Tuple::create`); the count the construction
 * gives the creator is the share the pass holds, and the tuple is in no root set, in no value and
 * in no pool, so nothing else holds it either.
 *
 * Under the count collector a value dies when its count reaches zero: this one never does, and
 * the counts check finds it as an unreachable value whose count is still positive. The collection
 * names it and stops the run, and a run that makes no collection is named by the check at the end.
 * It exists for the plan entries that assert that stop, the way `test::short_record` exists for the
 * release check: a check no reading can turn red is not a check.
 */

#include "camel/passes/test/leak_count.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/execute/pass/registration.h"

#include <ostream>

using camel::core::context::context_ptr_t;

namespace {

/// Leaks one share: a tuple made here is never released and nothing else names it.
class LeakCountTestPass final : public GraphIRPass {
  public:
    explicit LeakCountTestPass(const context_ptr_t &ctx) : GraphIRPass(ctx) {}

    const Function *apply(const camel::runtime::Program *program, std::ostream &) override {
        auto &heap = camel::core::mm::autoSpace();
        // The count the construction takes is the one share: the pointer is not kept, not
        // released, and the tuple is in no root set. The zero-field tuple is the smallest value
        // the count collector counts; a padded or fixed-shape value would be counted the same.
        ::Tuple *leaked = ::Tuple::create(0, heap);
        (void)leaked;
        return passResultFunction(program);
    }
};

} // namespace

// The kernel this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    leakCountKernel, kLeakCountTestPass, camel::execute::makePass<LeakCountTestPass>());
