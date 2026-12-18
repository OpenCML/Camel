// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a rule application knows as constants, and the right side built with them.
 *
 * A `static` step is done where the graph is built (design principles 6.5): in ordinary code and
 * in a generic instance that is the build of the module, and on a rule's right side it is the
 * application of the rule. This header is the compile side's entry for that second time: the
 * rule engine has matched the left side and holds the values the left side bound to the rule's
 * `const` parameters, and it asks for the rule's right side to be built with those values as
 * known constants -- through the same evaluator (`const_eval`) and the same expansion an ordinary
 * `static` step takes: a `static loop`/`static for` whose bound is a known value is unrolled at
 * build time, a `static` call over known arguments is computed, and no engine node is opened for
 * either.
 *
 * The values are the ones the left side matched, so an instance is one per (types, with values,
 * bound values): the bindings are part of the instance key, like the `with` values of a rule.
 * An instance built without the bindings its right side reads is not made, and `why` names the
 * binding it needed.
 */

#pragma once

#include "rule_templates.h"
#include "types.h"

#include "camel/core/data/base.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::core::type {
class Type;
}

namespace camel::compile::gir {

/// One name the application site knows as a constant: a rule parameter the left side matched as a
/// constant (`const k: int`), or a value the caller already knows. The name is the one the right
/// side writes (`k`).
struct StaticBinding {
    std::string name;
    camel::core::data::data_ptr_t value;
    camel::core::type::Type *type = nullptr;
};

using StaticBindings = std::vector<StaticBinding>;

/// Why a marked step could not be done at build time, for a report or a `why_not` that wants more
/// than the sentence. `None` when the step was done or is only deferred to the rule engine.
enum class StaticStepProblem : uint8_t {
    None,
    /// The callee is a function value the build does not know (a parameter, a value chosen at run
    /// time), so there is no body to expand.
    UnknownCallee,
    /// The callee has no body (a native declaration, an operator implemented in C++), so a `static`
    /// call of it has nothing to expand and can only compute.
    NoBody,
    /// The callee is not a function.
    NotAFunction,
    /// A value this step needs is unknown at build time: the index of a `static` access, the bound
    /// of a `static` loop, the argument of a `static` call with no body to expand.
    NotKnown,
    /// The known part of the computation faults (a division by zero, an index out of range).
    Faults,
    /// The computed value is not a kind a constant can have.
    ResultNotConstant,
    /// The evaluation nests deeper than the evaluator follows.
    TooDeep,
};

struct StaticStepFailure {
    StaticStepProblem problem = StaticStepProblem::None;
    std::string reason;
};

/// The instance of `ruleId` at `types`, with the `with` values and the matched `const` bindings
/// `bindings`: the right side is built with the bindings as known constants, through the same
/// evaluator and the same `static` expansion an ordinary marked step takes. The bindings are part
/// of the instance key: two asks with the same values answer one instance. `bindings` names the
/// rule's `const` parameters (the names `ruleStaticBindings` answers), each with the value the
/// left side matched.
size_t genericRuleInstanceBound(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindings &bindings);

const camel::compile::gir::GenericRuleInstance *genericRuleInstanceBoundByName(
    camel::core::context::Context &context, std::string_view name,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindings &bindings, std::string &why);

/// The names of a rule's `const` parameters whose values its right side reads at build time: what
/// the rule engine must bind (and hand to `genericRuleInstanceBound`) for a match. In the order
/// the declaration writes them; empty when the right side has no step that needs one, and the
/// ordinary `genericRuleInstance` is the ask.
std::vector<std::string> ruleStaticBindings(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types);

} // namespace camel::compile::gir