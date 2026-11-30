// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The pass specification and declaration readers that need the parser (the kernel's side is
// src/kernel/execute/pass_spec.h). Internal to the parse layer: the pipeline reaches parseSpec
// through the reader installed by pass_declarations.cpp.

#pragma once

#include "execute/pass_spec.h"

#include "camel/parse/ast/base.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace camel::execute::detail {

/// Reads the parameters a pass declaration writes in its `with <...>` list: their names, the
/// types the declaration gives them (a scalar, `int[]`, and the `?` of a nullable one), and the
/// constants their defaults evaluate to. The declaration is an ordinary Camel function
/// declaration, so this reads the same nodes the language's own signature does.
std::vector<PassParam> readPassParams(
    const camel::parse::ast::node_ptr_t &withParams, std::string_view passName);

/// Splits the specification into the pass name and the `key=value` words after it, reading each
/// value as a Camel constant expression with the language's own parser.
std::optional<ParamProblem> parseSpec(const std::string &spec, ParsedSpec &out);

} // namespace camel::execute::detail
