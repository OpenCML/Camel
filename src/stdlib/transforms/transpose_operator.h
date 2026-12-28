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

#include "camel/core/forward.h"
#include "camel/core/oper_id.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/func.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::transforms {

/// The URI the reverse transform's operator is registered under. One spelling: the registration
/// (`jvp_operator.cpp`) and the lift that recognises a value of it (`jvp.cpp`) both read this, and
/// a reader that has a node compares the id `transposeOperator()` gives, not the text.
inline constexpr std::string_view kTransposeUri = "transforms:transpose";

/// The table's id for `kTransposeUri`, resolved once: what a reader compares instead of URI text
/// (docs/design/operators/record.cn.md 3). `kNoOper` when the table does not know the operator,
/// which matches no node.
camel::core::OperId transposeOperator();

struct TransposeRefusal;
/// Raise the same diagnostic for a transpose requested directly or while staging a cut.
[[noreturn]] void throwTransposeRefusal(const TransposeRefusal &refusal);

/// `transpose(f)` for the function value `f`: the transposed member closed over `f`'s closure, as
/// the operator answers it. The jvp lift of a `transpose` call asks it for the member and lifts it
/// itself (jvp_operator.cpp, `liftTransposeKernel`). `family` is the rule set the member's laws are
/// declared in (`reinterp_operator.h#ruleFamilyOfCall`): the member asks it and nothing else.
slot_t transposeFunctionValue(
    ::Function *function, camel::core::context::Context &ctx,
    const camel::core::RuleFamily &family);

/// The rule set the transpose builds its members from, as one value: the family the transpose host
/// was registered with (`reinterp_operator.h#ruleFamilyOfCall`). A transpose a pass makes for
/// itself carries no rule set value -- `split`'s pullback, the jvp lift of a transposed function --
/// and asks here instead of naming the module.
camel::core::RuleFamily transposeRuleFamily();

/// The operator groups this module adds to `transforms:transpose`.
const std::vector<oper_group_ptr_t> &transposeOperatorGroups();

/// The kernels of those groups, merged into the module's table by `operatorKernels`.
std::unordered_map<std::string, operator_t> transposeOperatorKernels();

/// Files the reverse-mode rule set as a host of `reinterp`, so `reinterp<transpose_rules>(f)` is
/// `transpose(f)` and answers the same type (`reinterp_operator.h#ReinterpHost`). The kernel is
/// this file's `transposeKernel`; the host is registered by the module, beside the other
/// transforms'.
void registerTransposeOperatorMetadata();

} // namespace camel::transforms