// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "report.h"

#include "camel/core/error/diagnostics/messages/semantic.h"

namespace camel::compile::typecheck {

using camel::core::error::SemanticDiag;

void reportNoMatchingFunction(
    camel::core::error::Diagnostics &sink, camel::source::origin_id_t origin,
    const std::string &argumentTypes, const std::string &overloads) {
    sink.of(SemanticDiag::NoMatchingFunction).atOrigin(origin).commit(argumentTypes, overloads);
}

} // namespace camel::compile::typecheck
