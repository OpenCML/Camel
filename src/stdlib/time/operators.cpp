// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include <format>
#include "operators.h"
#include "camel/compile/gir.h"
#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/function_call.h"
#include "camel/utils/strpt.h"

#include <chrono>
#include <cmath>
#include <vector>

namespace mm = camel::core::mm;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::rtdata;
using namespace camel::core::type;
#include <cstring>
#include <ctime>

#if defined(_WIN32)
#include <windows.h>
#endif

std::unordered_map<std::string, operator_t> getTimeOpsMap() {
    return {
        {"now", __time_now__},
        {"timed", __time_timed__},
        {"strftime", __time_strftime__},
        {"strptime", __time_strptime__},
    };
}

slot_t __time_now__(ArgsView &with, ArgsView &norm, Context &ctx) {
    using namespace std::chrono;
    auto now       = system_clock::now();
    double seconds = duration_cast<duration<double>>(now.time_since_epoch()).count();
    return toSlot(seconds);
}

// The function value this operator is given, run once, and how long that call took in whole
// nanoseconds. The shape is `ElementShape::Isolate` (operator_semantics.h): the function is the
// first ordinary operand and the rest are its arguments, so a call that reaches here hands the
// function at operand 0. The call itself goes through the running backend's function-call service
// (camel/execute/function_call.h): the fast VM re-enters through its own frames, so what is timed
// is the computation and not a trampoline around it, and a backend that has no service refuses
// here instead of answering a time for a call it did not make.
//
// `steady_clock` is the clock of a span and `system_clock` (what `now` reads) the clock of a
// moment: the first cannot jump backwards when the machine's date is corrected, which is what
// makes a measured span mean something. The duration is a whole number of nanoseconds although a
// moment is a fraction of a second, because a span is counted and not known, and because a span
// taken as a difference of two fractional seconds loses exactly the resolution it is asked for.
slot_t __time_timed__(ArgsView &with, ArgsView &norm, Context &ctx) {
    using namespace std::chrono;
    (void)with;
    GUARD(norm.size() >= 1, "a timed call must be given the function it runs.");
    Function *callee = norm.get<Function *>(0);
    GUARD(callee != nullptr, "a timed call's function value is null.");
    std::vector<slot_t> arguments;
    arguments.reserve(norm.size() - 1);
    for (size_t i = 1; i < norm.size(); ++i) {
        arguments.push_back(norm.slot(i));
    }
    const auto begin   = steady_clock::now();
    const slot_t value = camel::execute::invokeFunction(ctx, callee, {}, arguments);
    const auto elapsed = duration_cast<nanoseconds>(steady_clock::now() - begin).count();
    // The pair the declaration states: filled the way every tuple value is, through the type the
    // call's result has. The caller roots the result after this returns (function_call.h).
    const auto *resultType = static_cast<const TupleType *>(norm.resultType());
    GUARD(
        resultType != nullptr && resultType->code() == TypeCode::Tuple && resultType->size() == 2,
        "a timed call answers the result of the call and the nanoseconds it took.");
    auto *pair = Tuple::create(2, mm::autoSpace());
    pair->set<slot_t>(0, value, resultType);
    pair->set<slot_t>(1, toSlot(static_cast<Int64>(elapsed)), resultType);
    return toSlot(pair);
}

// The text of a moment is always in UTC: the same moment gives the same text on every machine.
slot_t __time_strftime__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const double timestamp = norm.get<Float64>(0);
    String *fmt_obj        = with.get<String *>(0);

    // 1e15 seconds is far beyond any calendar the C library keeps; the bound also keeps the
    // conversion to an integer defined.
    std::tm tm{};
    bool inRange = std::isfinite(timestamp) && std::fabs(timestamp) < 1.0e15;
    if (inRange) {
        const std::time_t tt = static_cast<std::time_t>(std::floor(timestamp));
#if defined(_WIN32)
        inRange = gmtime_s(&tm, &tt) == 0;
#else
        inRange = gmtime_r(&tt, &tm) != nullptr;
#endif
    }
    if (!inRange) {
        throwRuntimeFault(
            RuntimeDiag::TimeFormatFailed,
            "time.strftime",
            std::format("the timestamp {} is outside the range of calendar time", timestamp));
    }
    const std::string &fmt = fmt_obj->toString();
    char buffer[128]       = {0};
    if (std::strftime(buffer, sizeof(buffer), fmt.c_str(), &tm) == 0) {
        throwRuntimeFault(
            RuntimeDiag::TimeFormatFailed,
            "time.strftime",
            std::format(
                "the format '{}' gives no text, or more than {} characters",
                fmt,
                sizeof(buffer) - 1));
    }
    return toSlot(String::from(buffer, mm::autoSpace()));
}

// The fields of the text are taken as UTC, so the moment does not depend on the time zone of
// the machine. A text that does not have the format is an error value: it came from outside.
slot_t __time_strptime__(ArgsView &with, ArgsView &norm, Context &ctx) {
    static const TupleType *resultType = TupleType::fallible(Type::Float64());
    String *str_obj = norm.get<String *>(0);
    String *fmt_obj = with.get<String *>(0);
    std::tm tm{};
    if (!myStrptime(str_obj->toString(), fmt_obj->toString(), tm)) {
        return makeError(
            "ParseError",
            std::format(
                "the text '{}' does not have the format '{}'",
                str_obj->toString(),
                fmt_obj->toString()),
            "<time::strptime>");
    }
#if defined(_WIN32)
    const std::time_t utc = _mkgmtime(&tm);
#else
    const std::time_t utc = timegm(&tm);
#endif
    // -1 is also the last second of 1969; the fields say which it is.
    if (utc == static_cast<std::time_t>(-1) && tm.tm_year != 69) {
        return makeError(
            "ParseError",
            std::format(
                "the time read from '{}' cannot be represented as a timestamp",
                str_obj->toString()),
            "<time::strptime>");
    }
    return makeOk(toSlot(static_cast<double>(utc)), resultType);
}
