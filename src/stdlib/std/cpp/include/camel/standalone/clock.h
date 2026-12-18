// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The calendar of the programs std::cpp writes: `time::strftime` (modules/time/operators.cpp,
 * __time_strftime__).
 *
 * A moment is a number of seconds since the epoch, a `float`, and the text of it is always UTC:
 * the same moment gives the same text on every machine. The text is the C library's `strftime`
 * over a `std::tm` taken from `gmtime`, which is the library's own path -- so the conversion
 * specifiers, and the platform's answers for them, are exactly the interpreter's.
 *
 * Both refusals are the interpreter's, with the same cause: a timestamp outside the range of
 * calendar time (a non-finite one included), and a text that `strftime` cannot write (a format
 * that gives no text, or one longer than the buffer). These take two Sites, each report carrying
 * one value -- the timestamp, and the format.
 */

#pragma once

#include "camel/rt/core.h"
#include "camel/standalone/format.h"
#include "camel/standalone/str.h"

#include <cmath>
#include <cstring>
#include <ctime>
#include <string>

namespace camel::standalone {

using namespace camel::rt;

/// `time::strftime(seconds, format)` (time:strftime): the moment written by the format, in UTC.
inline Str
formatTime(double timestamp, const Str &format, const Site &rangeSite, const Site &textSite) {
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
    if (!inRange) [[unlikely]] {
        fault(
            rangeSite,
            {camel::rt::detail::vformat("{}", {camel::rt::detail::formatArg(timestamp)})});
    }
    const std::string text = format.str();
    char buffer[128]       = {0};
    if (std::strftime(buffer, sizeof(buffer), text.c_str(), &tm) == 0) [[unlikely]] {
        fault(textSite, {format.str()});
    }
    return Str(std::string_view(buffer, std::strlen(buffer)));
}

} // namespace camel::standalone