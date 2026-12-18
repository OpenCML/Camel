// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The fault boundary `attempt` in the programs std::cpp writes, as the schedulers carry it out
 * (src/stdlib/std/nvm/nodevm.cpp, evalMarkedOperator_isolate). The call of the function is a call
 * like any other: it counts as one more open call, checked at the operator's site (core.h, call()).
 * `map`, `filter`, `fold` and `foreach` are library functions written in Camel and are written out
 * as the functions and repetitions they are.
 */

#pragma once

#include "camel/rt/core.h"
#include "camel/standalone/array.h"
#include "camel/standalone/opt.h"

#include <cstdio>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace camel::standalone {

using namespace camel::rt;

/// The marked call a fault boundary makes (:mark/isolate, design principles 3.9): the
/// call of `f` in which a fault becomes the failed value of the result, with the fault's kind,
/// message and location (src/kernel/execute/fault_isolation.cpp). The call counts like any other,
/// checked outside the boundary: a recursion limit reached by the call itself is not isolated.
/// `exit` passes through. Output written before the fault stays written.
template <typename R, typename F, typename... A>
Fallible<R> attempt(Depth depth, const Site &site, const F &f, A &&...args) {
    const Depth inner = call(depth, site);
    try {
        using Result = std::remove_cvref_t<decltype(f(inner, std::forward<A>(args)...))>;
        if constexpr (std::is_void_v<Result>) {
            f(inner, std::forward<A>(args)...);
            return Fallible<R>(R{});
        } else if constexpr (std::is_same_v<Result, Fallible<R>>) {
            // A function that gives a `T!` itself: its value is the result as it is.
            return f(inner, std::forward<A>(args)...);
        } else {
            return Fallible<R>(f(inner, std::forward<A>(args)...));
        }
    } catch (const Fault &fault) {
        return Fallible<R>::failure(Error{fault.kind(), fault.message(), fault.location()});
    }
}

/// An error value nobody handled reached the exit of `main` (design principles 3.9): the
/// report of `site` (rendered without a position) with the error's kind and message, and the
/// position the error records; on standard error, after the output. Gives the exit code 1.
inline int unhandled(const Site &site, const Error &error) {
    std::string message(error.message.view());
    while (!message.empty() && message.back() == '.') {
        message.pop_back();
    }
    const std::vector<std::string> values{error.kind.str(), message};
    std::string text = withValues(site.text, values);
    if (!error.location.empty()) {
        const std::size_t firstLine = text.find('\n');
        text.insert(firstLine == std::string::npos ? text.size() : firstLine,
                    "\n  --> " + error.location.str());
    }
    std::fflush(stdout);
    std::fputs(text.c_str(), stderr);
    std::fputs("\n\n", stderr);
    return 1;
}

} // namespace camel::standalone
