// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The clock and its text forms. `now` reads the run's clock and `until` waits for a moment of it;
 * `strftime` writes a timestamp as text and `strptime` turns text into a timestamp, both in UTC and
 * both pure.
 *
 * The signatures are written once, in the declaration module `stdlib/time.cml` (design principles
 * 9.4). What is left here is what only C++ knows: the kernels in
 * operators.cpp, the executor that runs them, and the operator traits declared at load.
 */

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "executor.h"
#include "operators.h"
#include "registrations.gen.h"

using namespace camel::core::context;
using namespace camel::core::module;

TimeModule::TimeModule(context_ptr_t ctx) : BuiltinModule("time", ctx) {}

module_ptr_t TimeModule::create(context_ptr_t ctx) { return std::make_shared<TimeModule>(ctx); }

bool TimeModule::load() {
    if (loaded_)
        return true;
    ::camel::registrations::time::installExecutorFactories(context_);
    // The purity of every operator (design principles 3.3). `timed` is not one of them: it is a
    // library function in `time.cml`, and the clock it reads is the one `now` declares.
    camel::core::OperatorTable::instance().declare(
        "time",
        {
            // The clock.
            {"now", false},
            // The wait. It writes the clock as `now` does, and it runs for as long as it is asked
            // to, so nothing may order it against another access or drop it.
            {"until", false},
            // Turning a moment into text and back is in UTC and reads nothing: both are pure.
            {"strftime", true},
            {"strptime", true},
        });
    // What the time operators touch (docs/design/operators/record.cn.md 1): the clock, written rather than
    // read (design principles 3.3: it moves on without the program, so a moment is not a value to
    // be reused). This is the **operator's** own footprint, and it is what a declaration's clause
    // is held to: `now` promises `uses var clock` where it is declared, and the compiler refuses
    // that promise when the operator under it touches something else. The two are a promise and the
    // footprint it is checked against, not the same fact written twice -- a copy could drift in
    // silence, and this pair cannot.
    {
        using camel::core::sem::AccessMode;
        using camel::core::sem::externalAmbient;
        camel::core::OperatorTable::instance().declareResources(
            "time",
            {
                {"now", externalAmbient("clock", AccessMode::Write)},
                // A wait is an access to the same resource: the arrival is the clock reaching a
                // moment, so it is written there and ordered with `now` like any other write.
                {"until", externalAmbient("clock", AccessMode::Write)},
                // The two pure conversions state the empty access list: their declaration in
                // `time.cml` writes `pure`, and a clause is held to the operator's footprint.
                {"strftime", camel::core::sem::ResourceSpec{}},
                {"strptime", camel::core::sem::ResourceSpec{}},
            });
    }
    // The wait does not answer where it is written (design principles 3.3): a call of it hands the
    // moment to the runtime's table, and the node that holds it is complete when the arrival comes.
    // Declared with the clock it writes, in the same record, so a scheduler reads one statement of
    // the wait and not the operator's name. The list's type is written out: `{"until"}`, one name
    // on its own, would be a better match for the bool of declareArrivesLater(uri, arrives).
    camel::core::OperatorTable::instance().declareArrivesLater(
        "time",
        std::initializer_list<std::string_view>{"until"});
    // What a scheduler that stops at the node reads without running the blocking kernel: the
    // deadline the call writes, formed by the same argument check the kernel makes.
    camel::core::OperatorTable::instance().declareArrivalHook(
        "time",
        std::initializer_list<std::pair<std::string_view, camel::core::sem::ArrivalHook>>{
            {"until", &__time_arrival__}});
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_time(Context *ctx) { return new TimeModule(ctx->shared_from_this()); }
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(time, "time", createTimeExecutor);
