// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Operators of the standard modules that the programs std::cpp writes carry out themselves
 * (each as the module's implementation named with it does), so that using them does not make
 * a program depend on the runtime.
 */

#pragma once

#include "camel/standalone/array.h"
#include "camel/standalone/opt.h"
#include "camel/standalone/str.h"
#include "camel/utils/env.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

namespace camel::standalone {

/// `time.now()` (time:now, modules/time/operators.cpp): seconds since the epoch.
inline double now() {
    using namespace std::chrono;
    return duration_cast<duration<double>>(system_clock::now().time_since_epoch()).count();
}

/// `time.timed(f, x)` (time:timed, modules/time/operators.cpp): the value of the call `f(x)`
/// and the nanoseconds taken to compute it. A span is a count and not a moment, so the two clock
/// readings are taken around the call itself: what this answers is the call's own result, and
/// nothing about it may be computed early, moved past the readings or shared with another call
/// (design principles 3.4). `T` is the tuple type the result has, written with its two members
/// in that order. The call is one open call deeper than the caller, so a recursion that goes
/// through `timed` still reaches the limit, at the calls the callee makes.
template <typename T, typename F, typename X> T timedAs(F &&f, X &&x, Depth depth) {
    using namespace std::chrono;
    const auto began = steady_clock::now();
    auto value       = f(depth + 1u, std::forward<X>(x));
    const auto ended = steady_clock::now();
    const auto span  = duration_cast<nanoseconds>(ended - began).count();
    return T{std::move(value), static_cast<std::remove_cvref_t<decltype(T::_1)>>(span)};
}

/// `env.get_env(name)` (env:get_env, modules/env/operators.cpp): the variable's value, null when it
/// is not set; a variable set to the empty text gives the empty text.
inline Opt<Str> getEnv(const Str &name) {
    // The one place that reads the environment (camel/utils/env.h): through the wide interface
    // on Windows, so that a value the process code page cannot express is not lost here either.
    const std::optional<std::string> value = ::getEnvIfSet(name.str().c_str());
    return value ? Opt<Str>(Str(*value)) : Opt<Str>();
}

} // namespace camel::standalone
