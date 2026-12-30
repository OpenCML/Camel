// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The run's clock and arrival table, read through the API a stopping scheduler will use.
 *
 * One line for the test plan:
 *
 *   ARRIVAL held0=<n> held1=<n> advanced=<n> arrived_c=<cents> held2=<n> advanced2=<n>
 *           waited_c=<cents> now2_c=<cents> waits=<n> arrivals=<n> hook=<0|1> other_held=<n>
 *           other_now_c=<cents> held_before_end=<n> held3=<n> reset=<0|1> calls=<n> forgotten=<n>
 *           pending=<n>
 *
 * A virtual run starts at zero; `registerWait(2.0)` is held and not called until the table is
 * asked to take the earliest deadline; `forget` takes a later wait back so it is never called and
 * never advances the clock; `waitFor(3.25)` is the sequential back end's wait and answers its
 * deadline. A second context's table is empty while the first one holds a wait, and its own virtual
 * clock starts at zero: the tables are the contexts', not the process's. After the run scope the
 * clock is real again. `hook` is `time:until`'s arrival hook being registered: the operator says
 * what a scheduler waits for without running its blocking kernel.
 */

#include "camel/passes/test/arrival_table.h"

#include "camel/core/arrival_table.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/operator_table.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/program_fwd.h"

#include <cmath>
#include <cstddef>
#include <ostream>

namespace {

long cents(double seconds) { return std::lround(seconds * 100.0); }

} // namespace

const Function *ArrivalTableTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::core::context;
    camel::execute::ArrivalTable &table = context_->arrivalTable();

    const std::size_t held0 = table.held();
    const bool hook = camel::core::OperatorTable::instance().arrivalHook(
                          camel::core::OperatorTable::instance().intern("time:until")) != nullptr;

    std::size_t held1         = 0;
    std::size_t advanced      = 0;
    std::size_t held2         = 0;
    std::size_t advanced2     = 0;
    std::size_t heldBeforeEnd = 0;
    std::size_t held3         = 0;
    std::size_t otherHeld     = 0;
    std::uint64_t waits       = 0;
    std::uint64_t arrivals    = 0;
    double arrived            = 0.0;
    double waited             = 0.0;
    double now2               = 0.0;
    double otherNow           = 0.0;
    int calls                 = 0;
    int forgotten             = 0;
    int pending               = 0;
    bool reset                = false;
    {
        camel::execute::ClockRunScope clock(table, true);
        table.registerWait(2.0, [&](double moment) {
            ++calls;
            arrived = moment;
        });
        held1 = table.held();

        // A second context beside this one: its table is its own, empty while the first holds.
        context_ptr_t other = Context::create(EntryConfig{}, camel::core::error::DiagsConfig{});
        otherHeld           = other->arrivalTable().held();
        other->arrivalTable().beginRun(true);
        otherNow = other->arrivalTable().now();
        other->arrivalTable().endRun();

        advanced = table.advanceVirtualClock();
        held2    = table.held();

        const auto later = table.registerWait(5.0, [&](double) { ++forgotten; });
        table.forget(later);
        advanced2 = table.advanceVirtualClock();

        waited           = table.waitFor(3.25);
        now2             = table.now();
        const auto stats = table.stats();
        waits            = stats.waitsHeld;
        arrivals         = stats.arrivals;

        // Left held when the run ends: the end drops it and the callback never runs.
        table.registerWait(9.0, [&](double) { ++pending; });
        heldBeforeEnd = table.held();
    }
    held3 = table.held();
    reset = table.now() > 0.0;

    os << "ARRIVAL held0=" << held0 << " held1=" << held1 << " advanced=" << advanced
       << " arrived_c=" << cents(arrived) << " held2=" << held2 << " advanced2=" << advanced2
       << " waited_c=" << cents(waited) << " now2_c=" << cents(now2) << " waits=" << waits
       << " arrivals=" << arrivals << " hook=" << (hook ? 1 : 0) << " other_held=" << otherHeld
       << " other_now_c=" << cents(otherNow) << " held_before_end=" << heldBeforeEnd
       << " held3=" << held3 << " reset=" << (reset ? 1 : 0) << " calls=" << calls
       << " forgotten=" << forgotten << " pending=" << pending << "\n";
    return passResultFunction(program);
}

CAMEL_PASS_KERNEL(
    arrivalTableKernel, kArrivalTableTestPass, camel::execute::makePass<ArrivalTableTestPass>());