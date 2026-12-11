// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Forward-mode rules: where an operator's tangent rule comes from.
 *
 * A reverse rule is registered with its computation (camel/core/derivative.h, VjpRule). A forward
 * rule is not: it is written where every rule is written -- in a ruleset module, as a `rule` whose
 * left side is the operator -- and all this file answers is *where* it is written down.
 *
 * **Nothing is registered per operator.** The key a rule is filed under is a fact about the
 * operator, so it is read off the operator: `:op/add_d` is written `+` with two operands because
 * that is what `add` means, and `tensor:matmul` is written `matmul(...)` because that is the
 * operator's own name. A declaration names the operator it declares (`#op('std:op/idx_arr')`), and
 * a law's head that reads as a call of that declaration is filed under the operator itself at the
 * count the law is written with, so an operator the language gave no token to needs no list here as
 * long as some ruleset writes its law as that call. One operator has no such call: `xs[i]` is a
 * bracket form with no token, so it is the one entry of `ruleKeyExceptions()`, which says so in
 * words and is printed by the `std::rulesets` pass so that an exception is never silent. The
 * bracket form is the one operator with two keys, one per operand count (`xs[i]` and the
 * axis-carrying `xs[.., 0]`), so it holds an entry per count and the question carries the count
 * (`operandCount`).
 *
 * The name is read from the family's index every time it is asked for, never remembered from
 * registration time. That is what makes this an index consumer rather than a second copy of the
 * rules: remove a rule from the ruleset and the next question has no answer, which is exactly what
 * a transform must see.
 *
 * **What a caller is handed is a rule object, not a name to look up again.** A `RuleObject`
 * (`camel/core/rule_index.h`) carries the five facts a transform reads about a rule -- its name,
 * the operator its left side is written with, that operator's operand count, the function its right
 * side calls, and the names its left side binds -- and the compiler filed all five when it read the
 * declaration. So a caller here never touches the syntax tree, and never asks a second question of
 * the index: `RuleMatch::rule` is the answer.
 *
 * **A transform reads a family, and the family is an object it was handed.** `RuleFamily` below is
 * that object: the module a transform's laws are declared in, which answers the questions a walk
 * asks of it (`ruleOf`, `rulesOf`, `ruleByHead`). Which family a walk holds is decided where the
 * rule set is -- the type of the rule set value a call carries names the module, and the walk keeps
 * that answer (`reinterp_operator.h`, `ruleFamilyOfCall`) -- so this header names no module at all,
 * and a question asked here is always asked of the family the caller meant.
 */

#pragma once

#include "camel/core/rule_index.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace camel::core {

/// The key a rule is filed under in a ruleset family: the spelling of the rule's left side, and how
/// many operands that spelling takes (`-x` and `x - w` are two keys).
struct RuleKey {
    std::string head; // the operator of the rule's left side, e.g. "+"
    uint32_t arity = 0;
};

/// An operator whose key cannot be derived from the operator itself, and why. Every one of these is
/// an operator whose rule is written with a spelling the operator does not have -- a token the
/// language gave to another operator, or no token at all -- so the key is written down here once, in
/// words, instead of being derivable. The list is printed (`ruleKeyExceptionLines`) wherever the
/// ruleset index is reported: an exception that nobody reads is the same as a wrong answer.
struct RuleKeyException {
    std::string uri;   // the operator, e.g. "std:op/idx_arr"
    std::string head;  // the spelling its rule's left side is written with, e.g. "index_into"
    uint32_t arity = 0;
    std::string why; // why the key cannot be derived, in one sentence
};

/// The exceptions, in uri order.
std::span<const RuleKeyException> ruleKeyExceptions();

/// One line per exception: `uri -> head/arity because why`. What the `std::rulesets` pass prints.
std::vector<std::string> ruleKeyExceptionLines();

/// A ruleset module, as the family of laws a transform asks its questions of.
///
/// The name is the module the laws are declared in (`rulesets.jvp`), which is the name the index
/// files them under. A family built from an empty name answers `NoSuchFamily` to every question --
/// the answer an unloaded ruleset module gives -- so a walk handed no rule set refuses the way a
/// walk whose module is missing does.
class RuleFamily {
  public:
    explicit RuleFamily(std::string name) : name_(std::move(name)) {}

    /// The module's name, as the index files it (`rulesets.jvp`).
    const std::string &name() const { return name_; }

    /// What `uri`'s rule is right now, read from this family's index at this moment. `nullopt`
    /// when the operator has no key at all (which is not the same as a family that lacks the rule:
    /// the two are `NoRuleForPrimitive` and `NoSuchFamily` in the answer).
    ///
    /// `operandCount` is the operand count of the node the rule is asked for (`ruleKeyOf`): an
    /// operator whose spelling depends on how many operands it has gives a different key at each
    /// count, so a caller that knows the count asks with it. A caller that does not asks without it
    /// and gets the key the name alone settles.
    std::optional<RuleMatch>
    ruleOf(const std::string &uri, std::optional<size_t> operandCount = std::nullopt) const;

    /// Every rule `uri` could answer by in this family, in the order the family filed them: empty
    /// when the operator has no key or the family holds none.
    ///
    /// A key can hold several rules, because one spelling can name several operators (`float(x:
    /// float)` and `float(x: int)` are both `float` at one operand) and the *type* is what tells
    /// their laws apart. The index does not encode the type; this answers the candidates and the
    /// caller lets the engine decide -- it instantiates a rule at the operand's own type, and a
    /// rule whose condition does not hold there gives a named refusal instead of an answer.
    std::vector<RuleMatch>
    rulesOf(const std::string &uri, std::optional<size_t> operandCount = std::nullopt) const;

    /// `ruleOf`, for a *head* rather than an operator: a call's callee is a name the graph holds,
    /// not an operator with a URI, and a family files a rule for such a name like any other head
    /// (`func f(x)`, then `rule vmap_f(bx: RowsOf<T>)`). The answer is the same kind of object a
    /// URI is answered with.
    RuleMatch ruleByHead(const std::string &head, uint32_t arity) const;

  private:
    std::string name_;
};

/// The key the operator `uri`'s rule is filed under in `family`, derived from the operator itself:
/// nullopt when the operator's name says nothing about the rule's spelling (an operator that is not
/// written with a call or a token at all, and is not one of the exceptions).
///
/// `family` is needed for the arity of a module operator: `tensor:sum_axis` is `sum_axis` at three
/// operands, and three is a fact the family's index holds (`arityOfUri`), not one the name spells.
///
/// `operandCount` is how many operands the node the question is about actually has, and it is only
/// the exception table's business: an operator can spell one count one way and another count
/// another way -- `:op/idx_arr` is `index_into(x, i)` at two operands and `index_into_axis(x, i,
/// at)` at three -- and those two keys are written down as two exceptions under one URI. Without
/// the count the question can only be answered with the first of them. `nullopt` is the question
/// the operator's name alone can settle: the count is not asked, and the first exception under the
/// URI is the answer.
std::optional<RuleKey> ruleKeyOf(
    const std::string &family, const std::string &uri,
    std::optional<size_t> operandCount = std::nullopt);

/// What `uri`'s transpose rule is right now, read from `rulesets.transpose`'s index at this
/// moment. `nullopt` when the operator has no key at all (which is not the same as a family that
/// lacks the rule: the two are `NoRuleForPrimitive` and `NoSuchFamily` in the answer).
std::optional<RuleMatch>
transposeRuleOf(const std::string &uri, std::optional<size_t> operandCount);
std::optional<RuleMatch> transposeRuleOf(const std::string &uri);

/// Every rule `uri` could answer by in the transpose family, in filing order: what a caller that can
/// see the operands' types asks, so that two laws of one key are told apart by the values they meet
/// rather than by the order they were filed in. Empty when the operator has no key or the family
/// holds none there -- `transposeRuleOf` still tells those two apart (`NoSuchFamily`,
/// `NoRuleForPrimitive`).
std::vector<RuleMatch> transposeRulesOf(const std::string &uri, std::optional<size_t> operandCount);
std::vector<RuleMatch> transposeRulesOf(const std::string &uri);

} // namespace camel::core
