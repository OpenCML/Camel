// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The clock and its text forms. `now` reads the system clock; `strftime` writes a timestamp as
 * text and `strptime` turns text into a timestamp, both in UTC and both pure.
 *
 * The signatures are written once, in the declaration module `stdlib/time.cml` (design principles
 * 6.4). What is left here is what only C++ knows: the kernels in
 * operators.cpp, the executor that runs them, and the operator traits declared at load.
 */

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "executor.h"

using namespace camel::core::context;
using namespace camel::core::module;

TimeModule::TimeModule(context_ptr_t ctx) : BuiltinModule("time", ctx) {}

module_ptr_t TimeModule::create(context_ptr_t ctx) { return std::make_shared<TimeModule>(ctx); }

bool TimeModule::load() {
    if (loaded_)
        return true;
    context_ptr_t ctx = context_;
    context_->registerExecutorFactory("time", [ctx]() { return createTimeExecutor(ctx); });
    // The purity of every operator (design principles 3.3).
    camel::core::OperatorTable::instance().declare(
        "time",
        {
            // The clock.
            {"now", false},
            // Measuring is not pure either: it reads the clock, and the call it measures carries
            // the callee's effects (the access list below states both).
            {"timed", false},
            // Turning a moment into text and back is in UTC and reads nothing: both are pure.
            {"strftime", true},
            {"strptime", true},
        });
    // What the time operators touch (docs/design/op-semantics 8): the clock, written rather than
    // read (design principles 3.3: it moves on without the program, so a moment is not a value to
    // be reused). This is the **operator's** own footprint, and it is what a declaration's clause
    // is held to: `now` promises `uses var clock` where it is declared, and the compiler refuses
    // that promise when the operator under it touches something else. The two are a promise and the
    // footprint it is checked against, not the same fact written twice -- a copy could drift in
    // silence, and this pair cannot.
    {
        using camel::core::sem::AccessMode;
        using camel::core::sem::externalAmbient;
        using camel::core::sem::ResourceBinding;
        // `timed` touches two things and states both (design principles 3.3: a node's effect is the
        // union of what the operator touches itself and what the function it runs touches). Its own
        // is the clock, read around the call and written like `now` writes it. The other is the
        // callee's, and a callee is a value the node carries: naming the operand that carries it is
        // the declaration, because a static table cannot be narrower than "the function this
        // program was handed". A reader that has the value takes the callee's accesses, so
        // `std::opt` does not find the call free to move or drop.
        auto timed            = externalAmbient("clock", AccessMode::Write);
        timed.functionOperand = ResourceBinding{.kind = ResourceBinding::Kind::Norm, .index = 0};
        camel::core::OperatorTable::instance().declareResources(
            "time",
            {
                {"now", externalAmbient("clock", AccessMode::Write)},
                {"timed", timed},
            });
    }
    // How it calls its function: once, on the operands the declaration names, and the call's faults
    // are the call's own -- `timed` measures a call, it does not isolate it. So the operator is
    // declared to call graphs and given no element shape: an element shape says how the calls of a
    // higher-order operator are *combined* (a map's, a fold's, an isolated call's error value), and
    // none of those is what one measured call answers. What is left to say is that it calls graphs,
    // which is what has a backend install the function-call service the kernel runs its callee
    // through (the traits a native callback operator states).
    camel::core::OperatorTable::instance().set("time:timed", {.pure = false, .callsGraphs = true});
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_time(Context *ctx) { return new TimeModule(ctx->shared_from_this()); }
}
