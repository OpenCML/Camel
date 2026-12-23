// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one place `NoMatchingFunction` is reported.
 *
 * The checker finds that a call or operator has no matching overload, and reports it there when
 * an expression is written only in a `typeof` operand. The graph builder also reports the same
 * rule where its own build refuses a call whose arguments do not fit. Both use this emitter, so
 * the rule has one owner and one wording, and no site restates the diagnostic's name.
 */

#pragma once

#include "camel/core/error/diagnostics.h"
#include "camel/core/source/ids.h"

#include <string>

namespace camel::compile::typecheck {

void reportNoMatchingFunction(
    camel::core::error::Diagnostics &sink, camel::source::origin_id_t origin,
    const std::string &argumentTypes, const std::string &overloads);

} // namespace camel::compile::typecheck
