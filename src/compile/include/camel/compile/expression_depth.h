// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>

namespace camel::compile {

/// The deepest nesting of expressions the graph builders read before refusing the program with
/// SemanticDiag::ExpressionNestedTooDeep. A left-associative chain of `n` operands nests `n`
/// layers: the GCT builder counts the Data expressions of the AST, and the GIR builder counts the
/// expression nodes of the GCT it is handed, so the wrapper that carries a value (a `return`, a
/// binding, a block) is not a layer. The count sits below the depth at which the stack guard first
/// stops a variable chain on a Release build, so the count decides where a chain is refused; the
/// guard then stays only as the last resort for a shape whose stack use is larger than that
/// build's.
inline constexpr size_t kMaxExpressionNestingDepth = 448;

} // namespace camel::compile