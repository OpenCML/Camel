// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `transpose(f)` as an operator of the `transforms` module (see transpose.h).
 *
 * The wiring is `jvp`'s, copied rather than shared: a type resolver, a kernel and a registration.
 * The work is `buildTransposeGraph` (transpose/walk.cpp), which is the one place that knows what
 * `transpose(f)` is. Like `jvp`, it answers with a function value naming the graph it built, so `f`
 * itself is untouched.
 */

#pragma once

#include "camel/core/operator.h"
#include "camel/core/rtdata/func.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace camel::transforms {

struct TransposeRefusal;
/// Raise the same diagnostic for a transpose requested directly or while staging a cut.
[[noreturn]] void throwTransposeRefusal(const TransposeRefusal &refusal);

/// `transpose(f)` for the function value `f`: the transposed member closed over `f`'s closure, as
/// the operator answers it. The jvp lift of a `transpose` call asks it for the member and lifts it
/// itself (jvp_operator.cpp, `liftTransposeKernel`).
slot_t transposeFunctionValue(::Function *function, camel::core::context::Context &ctx);

/// The operator groups this module adds to `transforms:transpose`.
const std::vector<oper_group_ptr_t> &transposeOperatorGroups();

/// The kernels of those groups, merged into the module's table by `operatorKernels`.
std::unordered_map<std::string, operator_t> transposeOperatorKernels();

} // namespace camel::transforms