// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Text to number as a `T!` (:op/parse_int, :op/parse_float; tagged.cpp parseNumber) for the
 * programs std::cpp writes. The number rules are the kernel's (camel/utils/number_text.h); the
 * result is the standard library's error value and text, so this part stays with the heap
 * values until they move into the kernel.
 */

#pragma once

#include "camel/rt.h"

#include "camel/standalone/opt.h"
#include "camel/standalone/str.h"
#include "camel/utils/number_text.h"

#include <cstdint>
#include <string>
#include <type_traits>

namespace camel::standalone {

using namespace camel::rt;

namespace detail {

template <typename T>
Fallible<T> parseNumber(const Str &text, const char *what, const char *where) {
    T value{};
    camel::utils::NumberTextStatus status;
    if constexpr (std::is_floating_point_v<T>) {
        status = camel::utils::parseWholeFloat<T>(text.view(), value);
    } else {
        status = camel::utils::parseWholeInteger<T>(text.view(), value);
    }
    switch (status) {
    case camel::utils::NumberTextStatus::Ok:
        return Fallible<T>(value);
    case camel::utils::NumberTextStatus::OutOfRange:
        return Fallible<T>::failure(
            Error{
                Str("ParseError"),
                Str("'" + text.str() + "' is out of the range of " + what),
                Str(where)});
    default:
        return Fallible<T>::failure(
            Error{Str("ParseError"), Str("'" + text.str() + "' is not " + what), Str(where)});
    }
}

} // namespace detail

/// `parse_int(s)`: the integer the whole of `s` writes, or a ParseError.
inline Fallible<int64_t> parseInt(const Str &text) {
    return detail::parseNumber<int64_t>(text, "an integer", "<parse_int>");
}

/// `parse_float(s)`: the number the whole of `s` writes, or a ParseError.
inline Fallible<double> parseFloat(const Str &text) {
    return detail::parseNumber<double>(text, "a number", "<parse_float>");
}

} // namespace camel::standalone