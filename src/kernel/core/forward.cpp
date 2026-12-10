// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/forward.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"

#include <array>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace camel::core {

namespace {

/// The ruleset each transform's laws are declared in, by the module name the index files them
/// under: the answer `forwardRuleOf` and its siblings ask their own index for.
constexpr const char *kForwardFamily   = "rulesets.jvp";
constexpr const char *kTransposeFamily = "rulesets.transpose";
constexpr const char *kVmapFamily      = "rulesets.vmap";

/// The operators whose key cannot be derived, and why. This is the code a reader of the key finds first.
///
/// The six axis reductions are the same question in one shape: their URI keeps an identity of the
/// implementation (`tensor:mean_axis`), while the one spelling a program writes is the whole
/// reduction's name with the axis and the flag in angle brackets -- `mean<axis, keepdims>(xs)` --
/// so their laws are filed under `mean` at one operand, and the name inside the URI says neither
/// ( a reduction over an axis has one name).
const std::array<RuleKeyException, 4> kRuleKeyExceptions{{
    {"std:op/idx_arr",
     "index_into",
     2,
     "`xs[i]` is a bracket form, which is none of `a <op> b`, `<op> a` or `f(a, b)`, so the "
     "operator has no token a rule's left side could be written with; its rule is filed under the "
     "call `index_into(x, i)`, whose body the operator is"},
    {"std:op/idx_take",
     "index_take",
     2,
     "`xs[positions]` is the same bracket form with an array of positions in its first word: it "
     "answers a copy of the value with the first dimension read at those positions, and it has no "
     "token either, so its rule is filed under the call `index_take(x, positions)`"},
    {"std:struct/concat_arr",
     "concat_arr",
     2,
     "the join of two arrays is written `concat(a, b)`, the same spelling as the tensor join "
     "`concat<axis>(a, "
     "b)` at the same two operands the parentheses carry, so the `concat` a ruleset module imports "
     "is the "
     "tensor one and its rule is filed under the operator's own name, `concat_arr(a, b)`"},
    {"tensor:multiply",
     "mul_tensor",
     2,
     std::format(
         "`*/2` is already `{}`'s key and one key holds one rule, so the array product's rule "
         "is filed under the call `mul_tensor(x, w)`",
         uri::MultiplyDouble)},
}};

std::optional<RuleMatch> ruleIn(const char *family, const std::optional<RuleKey> &key) {
    if (!key.has_value()) {
        return std::nullopt;
    }
    return lookupRule(family, key->head, key->arity);
}

} // namespace

std::span<const RuleKeyException> ruleKeyExceptions() { return kRuleKeyExceptions; }

std::vector<std::string> ruleKeyExceptionLines() {
    std::vector<std::string> lines;
    lines.reserve(kRuleKeyExceptions.size());
    for (const RuleKeyException &exception : kRuleKeyExceptions) {
        lines.push_back(
            exception.uri + " -> " + exception.head + "/" + std::to_string(exception.arity) +
            " because " + exception.why);
    }
    return lines;
}

std::optional<RuleKey>
ruleKeyOf(const std::string &family, const std::string &uri, std::optional<size_t> operandCount) {
    for (const RuleKeyException &exception : kRuleKeyExceptions) {
        if (exception.uri == uri) {
            // A row of the table is the one place a key is not the URI's own answer: the rule it
            // names states its left side with a function. The row also states how many operands
            // that function takes, so a question that states a different count skips it.
            if (operandCount.has_value() && static_cast<size_t>(exception.arity) != *operandCount) {
                continue;
            }
            return RuleKey{exception.head, exception.arity};
        }
    }
    // An operator registered as the in-place form of another (`setInPlaceForm`: it writes its
    // result where its operand was) is that operator, and the law is filed under the form a
    // program names. The relation is the registration's, not this table's: ask the plain form.
    if (const std::optional<std::string_view> plain = OperatorTable::instance().plainForm(uri);
        plain.has_value()) {
        if (const auto byPlain = arityOfUri(family, std::string(*plain)); byPlain.has_value()) {
            return RuleKey{std::string(*plain), *byPlain};
        }
        if (operandCount.has_value() &&
            !lookupRules(family, std::string(*plain), static_cast<uint32_t>(*operandCount))
                 .empty()) {
            return RuleKey{std::string(*plain), static_cast<uint32_t>(*operandCount)};
        }
    }
    // The index is keyed by the operator's URI: a rule is filed under every operator its head
    // named (`rule_index.h#RuleObject::lhsOperatorUris`), and a spelling that names several
    // operators files it under each of their URIs. So the node's URI is the question, and how many
    // operands the operator takes is what the family's keys hold for it.
    auto arity = arityOfUri(family, uri);
    if (!arity.has_value() && operandCount.has_value() &&
        !lookupRules(family, uri, static_cast<uint32_t>(*operandCount)).empty()) {
        // One operator filed at two operand counts (`linear(x, w)` and `linear(x, w, b)`) has no
        // single arity to answer with, and the question states the node's own count: the key is the
        // URI at that count, when the family holds a rule there.
        return RuleKey{uri, static_cast<uint32_t>(*operandCount)};
    }
    if (!arity.has_value()) {
        // A rule whose head names a call the module's names could not place is filed under that
        // written name, and the last word of the operator's URI is the name a program calls it
        // (`tensor:matmul` is `matmul`). This is the one place a key is read from the spelling: the
        // branch above is the answer a call's own target gets, and this one asks the name the
        // declaration wrote.
        std::string_view tail = uri;
        if (const auto slash = tail.rfind('/'); slash != std::string_view::npos) {
            tail.remove_prefix(slash + 1);
        }
        if (const auto colon = tail.rfind(':'); colon != std::string_view::npos) {
            tail.remove_prefix(colon + 1);
        }
        const std::string written(tail);
        if (const auto byTail = arityOfUri(family, written); byTail.has_value()) {
            return RuleKey{written, *byTail};
        }
        if (operandCount.has_value() &&
            !lookupRules(family, written, static_cast<uint32_t>(*operandCount)).empty()) {
            return RuleKey{written, static_cast<uint32_t>(*operandCount)};
        }
        // An operator no ruleset writes a rule for, a call of a function (`std:op/fail`), a
        // variable read (`std:op/var/get`): no key, no guess.
        return std::nullopt;
    }
    return RuleKey{uri, *arity};
}

namespace {

/// Every rule `family` files under `uri`'s key, in filing order: the single answer a one-law key
/// holds, and every candidate a key that holds several laws holds. A family whose key says nothing
/// about the operator answers nothing, which is not the same as a family that holds no rule there.
std::vector<RuleMatch>
rulesIn(const std::string &family, const std::string &uri, std::optional<size_t> operandCount) {
    std::vector<RuleMatch> answers;
    const auto key = ruleKeyOf(family, uri, operandCount);
    if (!key.has_value()) {
        return answers;
    }
    std::vector<RuleObject> rules = lookupRules(family, key->head, key->arity);
    answers.reserve(rules.size());
    for (RuleObject &rule : rules) {
        answers.push_back(RuleMatch{RuleLookup::Found, std::move(rule)});
    }
    return answers;
}

} // namespace

std::optional<RuleMatch> forwardRuleOf(const std::string &uri, std::optional<size_t> operandCount) {
    return ruleIn(kForwardFamily, ruleKeyOf(kForwardFamily, uri, operandCount));
}

std::optional<RuleMatch> forwardRuleOf(const std::string &uri) {
    return forwardRuleOf(uri, std::nullopt);
}

std::vector<RuleMatch> forwardRulesOf(const std::string &uri, std::optional<size_t> operandCount) {
    return rulesIn(kForwardFamily, uri, operandCount);
}

std::vector<RuleMatch> forwardRulesOf(const std::string &uri) {
    return forwardRulesOf(uri, std::nullopt);
}

std::vector<RuleObject> forwardRules() { return rulesOf(kForwardFamily); }

std::optional<RuleMatch>
transposeRuleOf(const std::string &uri, std::optional<size_t> operandCount) {
    return ruleIn(kTransposeFamily, ruleKeyOf(kTransposeFamily, uri, operandCount));
}

std::optional<RuleMatch> transposeRuleOf(const std::string &uri) {
    return transposeRuleOf(uri, std::nullopt);
}

std::vector<RuleMatch>
transposeRulesOf(const std::string &uri, std::optional<size_t> operandCount) {
    return rulesIn(kTransposeFamily, uri, operandCount);
}

std::vector<RuleMatch> transposeRulesOf(const std::string &uri) {
    return transposeRulesOf(uri, std::nullopt);
}

std::optional<RuleMatch> vmapRuleOf(const std::string &uri, std::optional<size_t> operandCount) {
    return ruleIn(kVmapFamily, ruleKeyOf(kVmapFamily, uri, operandCount));
}

std::optional<RuleMatch> vmapRuleOf(const std::string &uri) {
    return vmapRuleOf(uri, std::nullopt);
}

std::vector<RuleMatch> vmapRulesOf(const std::string &uri, std::optional<size_t> operandCount) {
    return rulesIn(kVmapFamily, uri, operandCount);
}

std::vector<RuleMatch> vmapRulesOf(const std::string &uri) {
    return vmapRulesOf(uri, std::nullopt);
}

RuleMatch vmapRuleByHead(const std::string &head, uint32_t arity) {
    // Every way this can answer is the index's: `NoSuchFamily` (the batching ruleset is not loaded),
    // `NoRuleForPrimitive` (it holds no law for a call to that name at that count) and `Found`. The
    // caller reports the first two differently, so they are handed on rather than folded.
    return lookupRule(kVmapFamily, head, arity);
}

} // namespace camel::core
