// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one operator of the debug module (see operators.h).
 *
 * The kernel is not here: it is `__op_debug_print__` in `src/kernel/builtin/operators/io.cpp`,
 * beside `__op_print__`, because the text of the value it writes is the same text `print` writes --
 * the arguments' own form, or the form their format makes of them. Two spellings of that text
 * would be two answers to what `{}` writes for a value, and the two would drift.
 */

#include "operators.h"
#include "camel/core/resource_semantics.h"

#include "camel/builtin/operators/io.h"

#include "camel/core/derivative.h"
#include "camel/core/operator_table.h"

namespace camel::debug {

namespace {

using camel::core::context::Context;

/// `debug::print` writes the observed channel and gives its value back, so a derivative crosses it
/// unchanged: the tangent of the call is the tangent of the value it was given (design principles
/// 3.1 -- the observation changes nothing of what the program computes, which is why it may be
/// written in a pure function). The place of the call is the last ordinary argument and is a
/// constant, so no gradient reaches it.
void identityVjp(camel::core::VjpBuilder &builder, const camel::core::VjpCall &call) {
    if (call.inputs.empty()) {
        return;
    }
    if (auto dy = builder.gradientOf(call.output)) {
        builder.accumulateGradient(call.inputs[0], *dy);
    }
}

} // namespace

std::unordered_map<std::string, operator_t> operatorKernels() {
    return {
        {"print", &__op_debug_print__},
    };
}

void registerOperatorMetadata() {
    auto &table = camel::core::OperatorTable::instance();
    // Pure at the semantic layer: the write names an `observed` resource, so it changes nothing --
    // it does not enter a function's resource set and does not make the function impure -- and the
    // value it gives back is its argument's (design principles 3.1). It never faults: a value the
    // format cannot render writes one explanatory debug line and returns the value (evaluation/
    // resources 66-67), so no program result depends on the debug formatter.
    table.set("debug:print", {.pure = true, .elementwise = false, .mayFault = false});
    table.declareResources(
        "debug",
        {{"print",
          camel::core::sem::ResourceSpec{
              .accesses = {camel::core::sem::ambientAccess(
                  "channel",
                  camel::core::sem::AccessMode::Write,
                  camel::core::sem::ResourceModifiers{.observed = true})},
              .result   = camel::core::sem::ResultAlias{
                  .kind    = camel::core::sem::ResultAlias::Kind::Same,
                  .operand = 0}}}});
    // The place the call was written is one more, last ordinary argument: the builder adds the
    // position as a constant string when the arity of the call is one this spec names
    // (src/compile/src/gir/builder_call.cpp, `callSiteAtArity`). The declaration in `debug.cml`
    // states that position (`place: string = ''`), so a call of one value matches it outright; a
    // call of two values would be given the place as well and match nothing, which is the arity
    // error a second value should be rather than a second value silently taken as a place.
    table.declareCallSpec("debug:print", {.callSiteAtArity = 2, .callSiteAtArityFrom = 1});
    camel::core::DerivativeRegistry::instance().setRule("debug:print", &identityVjp);
}

} // namespace camel::debug