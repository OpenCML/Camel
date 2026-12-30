// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/execute/pass/base.h"

#include <memory>

namespace camel::jit {

/// `jit::compile`: the rewrite half of the `#jit` promise. It finds every call whose callee's graph
/// carries the `jit` fact, and writes `jit:exec` where the call stood -- the function as the
/// operator's `with` 0, the call's own `with` values after it, the call's arguments as its ordinary
/// ones, the rewritten graph handed back. It runs nothing: the scheduling pass written after it
/// does.
std::unique_ptr<GraphIRPass>
createJitCompilePass(const camel::core::context::context_ptr_t &context);

} // namespace camel::jit