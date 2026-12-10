// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/forward.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/base.h"

#include <array>
#include <format>
#include <utility>

namespace camel::core {

namespace {

/// The operations of the language that are written as a token, and what each is written with. The
/// table holds the ones whose **result has a tangent space**, because those are the ones a transform
/// has to ask about: `%`, `==`, `<`, `&&` and `!` are written tokens too, and they are absent because
/// their results are integers and booleans -- no space, no question. `^` was the one name missing
/// from that list with a float result (`pow_d` is a float raised to a float), which made `x ^ 2.0`
/// impossible to differentiate at all; it is here now.
///
/// The name is the operator's own (`:op/add_d` names `add`), so this table is about the *language's
/// spelling*, not about which operators exist: a module that declares another `add` overload is
/// spelled `+` too, and nothing here has to be told about it.
struct WrittenOperation {
    const char *name; // the name inside the URI, before its type suffix: `add` in `:op/add_d`
    const char *head; // the token the source writes it with: `+`
    uint32_t arity;
};

constexpr std::array<WrittenOperation, 10> kWrittenOperations{{
    {"add", "+", 2},
    {"sub", "-", 2},
    {"mul", "*", 2},
    {"div", "/", 2},
    {"neg", "-", 1},
    {"pow", "^", 2},
    {"gt", ">", 2},
    {"ge", ">=", 2},
    {"lt", "<", 2},
    {"le", "<=", 2},
}};

/// The operators whose key cannot be derived, and why. This is the code a reader of the key finds first.
///
/// The six axis reductions are the same question in one shape: their URI keeps an identity of the
/// implementation (`tensor:mean_axis`), while the one spelling a program writes is the whole
/// reduction's name with the axis and the flag in angle brackets -- `mean<axis, keepdims>(xs)` --
/// so their laws are filed under `mean` at one operand, and the name inside the URI says neither
/// ( a reduction over an axis has one name).
const std::array<RuleKeyException, 14> kRuleKeyExceptions{{
    {"std:op/idx_arr",
     "index_into",
     2,
     "`xs[i]` is a bracket form, which is none of `a <op> b`, `<op> a` or `f(a, b)`, so the "
     "operator has no token a rule's left side could be written with; its rule is filed under the "
     "call `index_into(x, i)`, whose body the operator is"},

    {"std:op/idx_arr",
     "index_into_axis",
     3,
     "the same bracket form at three operands is a read along the dimension the third word names "
     "(`xs[.., 0]`), and its rule is filed under `index_into_axis(x, i, at)` -- a key of its own, "
     "because the two-operand law answers an element of the first dimension only and one law is "
     "filed under one key"},

    {"std:op/idx_take",
     "index_take",
     2,
     "`xs[positions]` is the same bracket form with an array of positions in its first word: it "
     "answers a copy of the value with the first dimension read at those positions, and it has no "
     "token either, so its rule is filed under the call `index_take(x, positions)`"},

    {"std:op/slice_sub",
     "slice",
     5,
     "the node every spelling of a slice builds: a subscript (`t[a..b]`, `t[range(a, b, s)]`, "
     "`t[a..]`, `t[..b]`) and the function form (`slice(t, axis, start, end, step)`) are the same "
     "five words -- the value, the axis, the two bounds and the step. A subscript is none of "
     "`a <op> b`, `<op> a` or `f(a, b)`, and the call's own name takes one operand and the rest in "
     "`<>`, so the node has no token a rule's left side could be written with; its rule is filed "
     "under the call `slice(value, axis, start, end, step)`, the five words in the node's order"},

    {"std:op/slice_sub",
     "slice",
     4,
     "the function form `slice(value, axis, start, end)` leaves the step out: the kernel reads "
     "four words as step 1, and the builder does not add the word for a call written this way, so "
     "four is a shape a program can have"},

    {"std:op/slice_sub",
     "slice_stated",
     6,
     "the slice with the extents of the value it was taken from stated as a sixth word: the "
     "kernel "
     "reads the first five and ignores the rest, so it is the same slice, and it is what the "
     "linear "
     "half of a slice is written with -- a slice forgets how long the axis it took a range of was, "
     "and the law that transposes it has to scatter into an array of that length, which the "
     "cotangent does not say (a transpose law reads only known operands)"},

    {"std:struct/concat_arr",
     "concat_arr",
     2,
     "the join of two arrays is written `concat(a, b)`, the same spelling as the tensor join "
     "`concat<axis>(a, "
     "b)` at the same two operands the parentheses carry, so the `concat` a ruleset module imports "
     "is the "
     "tensor one and its rule is filed under the operator's own name, `concat_arr(a, b)`"},

    {"tensor:argmax_axis",
     "argmax",
     1,
     "the axis reduction is the whole form's name with the axis in `<>` (`argmax<axis, keepdims>("
     "xs)`), so its rule is filed under `argmax` at the one operand the parentheses carry"},

    {"tensor:argmin_axis",
     "argmin",
     1,
     "the axis reduction is the whole form's name with the axis in `<>` (`argmin<axis, keepdims>("
     "xs)`), so its rule is filed under `argmin` at the one operand the parentheses carry"},

    {"tensor:max_axis",
     "max",
     1,
     "the axis reduction is the whole form's name with the axis in `<>` (`max<axis, keepdims>(xs)`)"
     ", so its rule is filed under `max` at the one operand the parentheses carry"},

    {"tensor:mean_axis",
     "mean",
     1,
     "the axis reduction is the whole form's name with the axis in `<>` (`mean<axis, keepdims>("
     "xs)`), so its rule is filed under `mean` at the one operand the parentheses carry"},

    {"tensor:min_axis",
     "min",
     1,
     "the axis reduction is the whole form's name with the axis in `<>` (`min<axis, keepdims>(xs)`)"
     ", so its rule is filed under `min` at the one operand the parentheses carry"},

    {"tensor:multiply",
     "mul_tensor",
     2,
     std::format(
         "`*/2` is already `{}`'s key and one key holds one rule, so the array product's rule "
         "is filed under the call `mul_tensor(x, w)`",
         uri::MultiplyDouble)},

    {"tensor:sum_axis",
     "sum",
     1,
     "the axis reduction is the whole form's name with the axis in `<>` (`sum<axis, keepdims>(xs)`)"
     ", so its rule is filed under `sum` at the one operand the parentheses carry"},
}};

/// The three ruleset modules the three transforms read, named once, here. A transform asks
/// `vmapRuleOf` and this file answers it out of `rulesets.vmap`: which module a rule is written in
/// is a fact about the direction being transformed, and it belongs where "where is the rule" is
/// answered rather than in the caller.
constexpr const char *kForwardFamily   = "rulesets.jvp";
constexpr const char *kTransposeFamily = "rulesets.transpose";
constexpr const char *kVmapFamily      = "rulesets.vmap";

/// The name inside an operator URI: `:op/add_d` gives `add_d`, `tensor:sum_axis` gives `sum_axis`.
std::string nameOf(const std::string &uri) {
    const size_t colon = uri.rfind(':');
    return colon == std::string::npos ? uri : uri.substr(colon + 1);
}

/// The operation a `:op/` name spells: `add_d` gives `add`, `neg_f` gives `neg`. The type suffix is
/// whatever follows the first `_`; an operation written without one (`:op/add`) is its own name.
std::string operationOf(const std::string &name) {
    const size_t underscore = name.find('_');
    return underscore == std::string::npos ? name : name.substr(0, underscore);
}

/// The key of a conversion: the destination's spelling at one operand, and nothing else.
///
/// Which operators are conversions, and which types each one converts between, is written where
/// the operator is registered (`builtin/executors/builtin.cpp#kConversions`, handed to
/// `OperatorTable::declareConversion`): the registration that gives the operator its
/// implementation also gives its two types, because they are what the operator *is*. Reading it
/// off the letters of the name instead (`d` is float, `f` is f32, ...) would call
/// every name containing `to` a conversion, and `:op/var/get` -- an operator whose result is a
/// float and which converts nothing -- then got a conversion's key.
///
/// The *source* is deliberately not in the key. One spelling names several operators -- `float` at
/// one operand is `float(x: float)`, `float(x: int)`, `float(x: string)` and the rest -- so a key
/// that carried the source would be the index encoding a type, which is work the engine already
/// does: it instantiates a rule at the operand's own type and refuses by name when no instance is
/// made. The family files one rule per operand type under the spelling and `lookupRules` answers
/// them all; which of them answers is not the index's question.
std::optional<RuleKey> conversionKeyOf(const std::string &uri) {
    const auto conversion = camel::core::OperatorTable::instance().conversionTypesOf(uri);
    if (!conversion.has_value()) {
        return std::nullopt;
    }
    return RuleKey{camel::core::type::typeCodeToString(conversion->target), 1};
}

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
            // The exception table is the one place a key depends on the operand count: one URI can
            // spell one key at two operands and another at three. A question that states the count
            // skips the entries that do not hold it; a question that does not states none and takes
            // the first entry under the URI, which is the answer it has always had.
            if (operandCount.has_value() && static_cast<size_t>(exception.arity) != *operandCount) {
                continue;
            }
            return RuleKey{exception.head, exception.arity};
        }
    }
    // An operator of the language itself: `std:op/add_d` is written `+` with two operands, and the
    // name says which operation it is. "Of the core" is `isCoreOperatorUri`'s answer, and the path
    // below the protocol is `coreOperatorPath`'s: this file spells neither the protocol nor the
    // colon that starts a path, because a literal here would be a second place holding a spelling
    // that `operator_names.h` decides.
    const std::string_view path = coreOperatorPath(uri);
    if (isCoreOperatorUri(uri)) {
        if (path.starts_with("op/")) {
            const std::string operation = operationOf(std::string(path.substr(3)));
            for (const WrittenOperation &written : kWrittenOperations) {
                if (operation == written.name) {
                    return RuleKey{written.head, written.arity};
                }
            }
            // A conversion: `itod` is `float(x: i32)` and `dtod` is `float(x: float)` -- one
            // spelling at one operand, seven sources. The key is the destination's spelling; the
            // source is the engine's business, not the index's. The registration says which
            // operators are conversions and between which types; the URI is passed whole because
            // that is how it is registered.
            if (const auto conversion = conversionKeyOf(uri)) {
                return conversion;
            }
            // Another name under `op/` -- a call of a function (`std:op/fail`), a variable read
            // (`std:op/var/get`), an operator of the core no ruleset writes a rule for. No key, no
            // guess.
            return std::nullopt;
        }
        // A core-protocol path that is not `op/` is an operator a module of the standard library
        // defines (`std:struct/append_arr`, `std:enum/make`): it is a call with a name and a rule
        // like any module operator's, so it falls through to the branch below, which asks the
        // operator's own registration for that name (`OperatorTable::writtenName`, which follows
        // `setInPlaceForm`). Answering `nullopt` for every core-protocol URI is what left
        // `std:struct/append_arr_owned` without a key: an operator whose registration already said
        // which plain operator it is the in-place form of still had to be carried by a row of
        // `kRuleKeyExceptions` instead.
    }
    // A module's operator: its rule's left side is written as a call of its own name
    // (`matmul(x, w)`, `sum<axis, keepdims>(xs)`), and how many operands that takes is what the
    // family's index holds for that name.
    std::string name = nameOf(uri);
    auto arity       = arityOfHead(family, name);
    if (!arity.has_value() && operandCount.has_value() &&
        !lookupRules(family, name, static_cast<uint32_t>(*operandCount)).empty()) {
        // One spelling filed at two operand counts (`linear(x, w)` and `linear(x, w, b)`) has no
        // single arity to answer with, and the question states the node's own count: the key is the
        // spelling at that count, when the family holds a rule there.
        return RuleKey{name, static_cast<uint32_t>(*operandCount)};
    }
    if (!arity.has_value()) {
        // The operator's URI says where it lives and not what a program calls it
        // (`:struct/append_arr` is the call `append`): the name a rule's left side is written with
        // is the one the operator's own declaration gives, which the table answers. Asked only when
        // the URI's tail files nothing, so a key that was found by the tail is found as it was.
        const std::string written = OperatorTable::instance().writtenName(uri);
        if (written != name) {
            if (const auto byWritten = arityOfHead(family, written)) {
                name  = written;
                arity = byWritten;
            }
        }
    }
    if (!arity.has_value()) {
        return std::nullopt;
    }
    return RuleKey{name, *arity};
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
