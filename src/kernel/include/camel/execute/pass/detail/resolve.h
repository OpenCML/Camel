// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/// What one pipeline word resolves to, asked by the layer that dispatches it.
///
/// The driver resolves a word before it applies it, and that question belongs where the answer is
/// read. Nothing here changes a path: the pipeline's own reader is unchanged.
///
 /// Note on the qualifiers: this header is compiled inside \
amespace camel::execute\, where a
/// bare name does not find \camel::core::...\; every name below is therefore written absolute.

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/range.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/detail/pass_spec.h"
#include "camel/execute/pass/params.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace camel::execute {

struct ResolvedPass {
    PassFactory factory; // the pass with its parameters bound; null if not usable
    bool known = false;  // the name is a pass
    /// A parameter the call wrote wrongly: unknown, written twice, of the wrong type, or a
    /// required one left out.
    std::optional<camel::execute::detail::ParamProblem> paramProblem;
    /// A pass module that does not compile: its first error, as a secondary location and as the
    /// full diagnostic the report carries as the cause of its own.
    std::optional<std::string> problem;
    std::optional<DiagLabel> errorLocation;
    std::shared_ptr<const ::camel::core::error::Diagnostic> errorCause;
    /// A `<module>::<pass>` whose module is there and compiles but provides no such pass: the
    /// module, the name, what the module does provide, and whether it declares the name without
    /// exporting it.
    struct MissingPass {
        std::string module;
        std::string function;
        std::vector<std::string> provided;
        bool declaresUnexported = false;
    };
    std::optional<MissingPass> missingPass;
};

/// Resolves one specification: the pass name and its \key=value\ words. Prints nothing.
ResolvedPass
resolvePassWithModule(const std::string &spec, const ::camel::core::context::context_ptr_t &ctx);

} // namespace camel::execute