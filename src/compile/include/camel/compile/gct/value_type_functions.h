// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Type functions that read a compile-time value as well as type arguments (`Match<[rules]>`).
 *
 * The front end recognises such a function by this table, never by its name: a function the
 * compiler provides registers here the kind of value its argument is, the GCT reads that kind,
 * and the type it computes is registered with the type layer under the same name. The type a
 * declaration writes (`Match<rules>`) is a deferred application of the same function; the
 * concrete type a use writes (`Match<[plus_ten]>`) is built once and kept under the canonical
 * key of its value, so the declaration's instance and every use are the same type.
 */

#pragma once

#include "camel/core/type.h"
#include "camel/core/type/typevalue.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::parse::ast {
struct RuleMatchShape;
}
namespace camel::core::context {
class Context;
}

namespace camel::compile::gct {

/// What the one argument of a value type function is. A rule set is the first and currently the
/// only kind: a rule name or a literal array of rule names. A value parameter written there in a
/// declaration (`Match<rules>`) and a literal at a use are the two forms the GCT reads.
enum class ValueTypeFunctionArg : uint8_t { RuleSet };

struct ValueTypeFunctionSpec {
    std::string_view name;
    ValueTypeFunctionArg arg;
};

/// The registered value type function `name`, or nullptr when it is not one.
const ValueTypeFunctionSpec *findValueTypeFunction(std::string_view name);

/// Registers the type layer's evaluators and the matching rules once. Called wherever a value type
/// function is first read; idempotent.
void ensureValueTypeFunctionsRegistered();

/// The name a rule contributes to a rule-set value: the rule name the declaration qualified, with
/// the identity of the module that declares it (`Context::moduleIdentity`). A rule name means a
/// rule of one module, so two modules' rules of one name are two elements and `Match` of one is
/// not `Match` of the other. The way a use wrote the name is not part of it.
std::string ruleSetNameOf(const camel::parse::ast::RuleMatchShape &shape);

/// The value a rule set stands for. `names` are the rule names of the set in source order
/// (`ruleSetNameOf`), `single` says the set was written as one rule instead of an array. The
/// canonical key is by the resolved rules, so `Match<rule>` and `Match<[rule]>` are one type;
/// `text` is how the use wrote the set and is not part of its identity. `context` is the context
/// the use is compiled in (`matchTableTokenOf`): a `Match` record holds the Node/Graph types of the
/// context that built it, so its key is the context's and two contexts never share one record.
camel::core::type::TypeValue ruleSetValue(
    std::span<const std::string> names, bool single, const std::string &text,
    std::uint64_t context = 0);

/// The table of `Match` records of `ctx`, made on first use and owned by the context (its
/// `libraryState`): a record holds types declared by this context, so the table goes out of the
/// world with it and another context builds its own. Answers the number the context's records are
/// keyed by (`ruleSetValue`'s `context`).
std::uint64_t matchTableTokenOf(camel::core::context::Context &ctx);

/// The type built for a rule-set value, or nullptr when none has been built. The GCT builds it
/// where the use writes a literal rule set; the GIR resolves a deferred declaration through here.
camel::core::type::Type *findMatchType(const camel::core::type::TypeValue &value);
void rememberMatchType(const camel::core::type::TypeValue &value, camel::core::type::Type *type);

/// The names a rule-set value's key carries, for a report or a lookup.
bool ruleSetNamesOf(
    const camel::core::type::TypeValue &value, std::vector<std::string> &names, bool &single);

} // namespace camel::compile::gct