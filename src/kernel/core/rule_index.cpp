// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rule_index.h"

#include "camel/core/type/text.h"

#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace camel::core {

namespace {

std::mutex registryMutex;

// What the reader collected for a module, before the module is built: one entry per `rule`
// declaration, keyed by the declaring module's identity (`Context::moduleIdentity`), not its short
// name: two modules called `lib` in one program are two entries, each holding its own heads.
std::map<std::string, std::vector<RuleObject>> collected;

// The index a ruleset module answers questions from: family -> ("head@arity" -> the rules filed
// there, in filing order). A sorted map, so a lookup is one binary search and a family's rules are
// printable in a fixed order.
std::map<std::string, std::map<std::string, std::vector<RuleObject>>> indexed;

/// The key a rule is filed under: one of the operators its head resolved to, and that operator's
/// operand count.
std::string keyOf(const std::string &uri, uint32_t arity) {
    return uri + "@" + std::to_string(arity);
}

/// Whether two rules answer for the same operands: their parameter types are one list, compared as
/// types (`type::typeEquals` -- the relation the intern table, the graph's hashes and the e-graph
/// use for "the same type"). Not the text the two declarations were written with: `(x: (T))` and
/// `(x: T)` are one type and two texts, and two different types can be written alike once a name
/// resolves (`rule a::<T>(x: T)` beside `rule b(x: T)` where the module also declares `type T`).
///
/// A rule whose left side was never compiled has no list (nullopt), and that is not "no
/// parameters": no verdict is a refusal here, so the answer is "not known to be a duplicate".
bool sameParameterTypes(const RuleObject &left, const RuleObject &right) {
    if (!left.parameterTypes.has_value() || !right.parameterTypes.has_value()) {
        return false;
    }
    const std::vector<const camel::core::type::Type *> &one = *left.parameterTypes;
    const std::vector<const camel::core::type::Type *> &two = *right.parameterTypes;
    if (one.size() != two.size()) {
        return false;
    }
    for (size_t i = 0; i < one.size(); ++i) {
        if (!camel::core::type::typeEquals(one[i], two[i])) {
            return false;
        }
    }
    return true;
}

} // namespace

void collectRuleHead(
    const std::string &moduleKey, std::string head, std::string rule, std::string rhsCallee,
    std::string shape, std::string variables, std::string outerUses, uint32_t arity,
    uint32_t tokenStart, uint32_t tokenEnd, RulePackSite packSite) {
    RuleObject object;
    object.name       = std::move(rule);
    object.head       = std::move(head);
    object.arity      = arity;
    object.rhsCallee  = std::move(rhsCallee);
    object.variables  = std::move(variables);
    object.shape      = std::move(shape);
    object.outerUses  = std::move(outerUses);
    object.tokenStart = tokenStart;
    object.tokenEnd   = tokenEnd;
    object.packSite   = std::move(packSite);
    std::lock_guard<std::mutex> lock(registryMutex);
    collected[moduleKey].push_back(std::move(object));
}

std::vector<RuleObject> ruleHeads(const std::string &moduleKey) {
    std::lock_guard<std::mutex> lock(registryMutex);
    // Read, not emptied: a module built a second time in one process -- a pass's program, a library
    // beside a program -- asks once more and must be handed the rules it collected, or it would
    // file nothing and read as a ruleset whose every law is missing. `indexRule` answers the empty
    // string for a name it already holds, so the second filing leaves the index as the first one
    // wrote it. What the pool costs is one `RuleObject` per rule of a module this process read.
    const auto at = collected.find(moduleKey);
    if (at == collected.end()) {
        return {};
    }
    return at->second;
}

std::size_t ruleHeadCount(const std::string &moduleKey) {
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto at = collected.find(moduleKey);
    return at == collected.end() ? 0 : at->second.size();
}

void dropRuleHeadsFrom(const std::string &moduleKey, std::size_t count) {
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto at = collected.find(moduleKey);
    if (at == collected.end()) {
        return;
    }
    if (at->second.size() > count) {
        at->second.resize(count);
    }
}

std::string indexRule(const std::string &family, const RuleObject &rule) {
    std::lock_guard<std::mutex> lock(registryMutex);
    std::map<std::string, std::vector<RuleObject>> &rules = indexed[family];
    // `family` is the module name a transform asks under. The compiler files every module that
    // wrote rules (the index is also what lists a program's rules, `std::rulesets`), and the second
    // law of one head is refused only where the caller found a family
    // (`src/compile/include/camel/compile/gir/ruleset_tag.h#moduleDeclaresRuleSet`): the verdict
    // below is what the caller asked for, not a refusal this index makes on its own. Every operator
    // the head resolved to is a key of its own: a spelling that names one operator
    // (`+` at two operands is `std:op/add_d`) files the rule once, and a spelling that names a
    // group (`*` is `__mul__`, holding `mul_d`, `mul_f`, `mul_i32`) files it under each of the
    // group's URIs, because the transform asks by the URI of the node it stands on and knows no
    // group. A head that resolved to nothing is filed under the head as written: the rule states
    // its left side with a function of the ruleset, and no URI lookup asks for it.
    // A key a declaration resolved is the whole answer for that rule: `keyHead`/`keyArity` were
    // decided once, where the declaration's compiled graph was in hand (`gir/program.cpp`), so this
    // is a reader of that answer and not a second place to decide one. A rule with no resolution is
    // filed the older way: under each operator its head named, else under the head as written.
    std::vector<std::string> keys;
    uint32_t keyArity = rule.arity;
    if (!rule.keyHead.empty()) {
        keys.push_back(rule.keyHead);
        keyArity = rule.keyArity;
    } else if (rule.lhsOperatorUris.empty()) {
        keys.push_back(rule.head);
    } else {
        keys = rule.lhsOperatorUris;
    }

    std::string duplicate;
    for (const std::string &key : keys) {
        std::vector<RuleObject> &slot = rules[keyOf(key, keyArity)];
        bool filed                    = false;
        for (const RuleObject &there : slot) {
            if (there.name == rule.name) {
                filed = true; // one module built twice files its rules twice
                break;
            }
            // Two rules of one operator that cannot be told apart -- one operand count, one
            // compiled parameter-type list -- are a duplicate: neither can be preferred, and a
            // family that holds both would answer by filing order. The condition is *not* part of
            // that test: a `when` clause is a question about the same operands, not a different
            // shape, so two laws of one parameter-type list are one law written twice whatever
            // their guards say. Two rules whose parameter types differ answer for different
            // operands (`(T[...], T[...])` and `(T[...], T)`, `(x: S)` and `(x: int)`), and the
            // choice between them is the engine's, made where the operand types are known
            // (`lookupRules`).
            if (sameParameterTypes(there, rule)) {
                duplicate = there.name;
                break;
            }
        }
        if (!duplicate.empty()) {
            return duplicate;
        }
        if (!filed) {
            slot.push_back(rule);
        }
    }
    return {};
}

std::vector<RuleObject>
lookupRules(const std::string &family, const std::string &uri, uint32_t arity) {
    std::lock_guard<std::mutex> lock(registryMutex);
    std::vector<RuleObject> rules;
    const auto familyAt = indexed.find(family);
    if (familyAt == indexed.end()) {
        return rules;
    }
    const auto at = familyAt->second.find(keyOf(uri, arity));
    if (at == familyAt->second.end()) {
        return rules;
    }
    rules = at->second;
    return rules;
}

RuleMatch lookupRule(const std::string &family, const std::string &uri, uint32_t arity) {
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto familyAt = indexed.find(family);
    if (familyAt == indexed.end()) {
        return RuleMatch{RuleLookup::NoSuchFamily, {}};
    }
    const auto at = familyAt->second.find(keyOf(uri, arity));
    if (at == familyAt->second.end() || at->second.empty()) {
        return RuleMatch{RuleLookup::NoRuleForPrimitive, {}};
    }
    // One answer when the key holds one rule. A key that holds several is a family the engine
    // dispatches over, and this question -- "which rule is it" -- has no single answer: the caller
    // that has to choose asks `lookupRules` and lets the engine decide.
    if (at->second.size() > 1) {
        return RuleMatch{RuleLookup::NoRuleForPrimitive, {}};
    }
    return RuleMatch{RuleLookup::Found, at->second.front()};
}

RuleMatch
lookupDeclarationRule(const std::string &family, const std::string &declared, uint32_t arity) {
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto familyAt = indexed.find(family);
    if (familyAt == indexed.end()) {
        return RuleMatch{RuleLookup::NoSuchFamily, {}};
    }
    // The law is filed under the name its head is written with: the function's own name. A law
    // written for an operator whose name ends in the same word (`:op/len`, `array:sum_l`) is filed
    // under that name too and is not this call's law -- its `declaredHead` is empty -- so the
    // candidate is a rule only when it names the very declaration the call names.
    const size_t qualifier = declared.rfind("::");
    const std::string written =
        qualifier == std::string::npos ? declared : declared.substr(qualifier + 2);
    const auto at = familyAt->second.find(keyOf(written, arity));
    if (at == familyAt->second.end() || at->second.empty()) {
        return RuleMatch{RuleLookup::NoRuleForPrimitive, {}};
    }
    const RuleObject *answer = nullptr;
    for (const RuleObject &rule : at->second) {
        if (rule.declaredHead != declared) {
            continue;
        }
        if (answer != nullptr) {
            return RuleMatch{RuleLookup::NoRuleForPrimitive, {}};
        }
        answer = &rule;
    }
    if (answer == nullptr) {
        return RuleMatch{RuleLookup::NoRuleForPrimitive, {}};
    }
    return RuleMatch{RuleLookup::Found, *answer};
}

std::optional<uint32_t> arityOfUri(const std::string &family, const std::string &uri) {
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto familyAt = indexed.find(family);
    if (familyAt == indexed.end()) {
        return std::nullopt;
    }
    // The keys are `uri@arity`, so the family's map is scanned for this operator and the answer is
    // given only when there is exactly one: two arities of one operator are two rules, and a caller
    // that has only the URI would be guessing.
    const std::string prefix = uri + "@";
    std::optional<uint32_t> found;
    for (const auto &[key, rules] : familyAt->second) {
        (void)rules;
        if (key.rfind(prefix, 0) != 0) {
            continue;
        }
        if (found.has_value()) {
            return std::nullopt;
        }
        found = static_cast<uint32_t>(std::stoul(key.substr(prefix.size())));
    }
    return found;
}

std::string rhsCalleeOf(const std::string &family, const std::string &rule) {
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto familyAt = indexed.find(family);
    if (familyAt == indexed.end()) {
        return {};
    }
    std::string callee;
    for (const auto &[key, rules] : familyAt->second) {
        (void)key;
        for (const RuleObject &filed : rules) {
            if (filed.name == rule) {
                callee = filed.rhsCallee;
            }
        }
    }
    return callee;
}

std::vector<std::string> ruleFamilies() {
    std::lock_guard<std::mutex> lock(registryMutex);
    std::vector<std::string> families;
    families.reserve(indexed.size());
    for (const auto &[family, rules] : indexed) {
        (void)rules;
        families.push_back(family);
    }
    return families;
}

std::vector<RuleObject> rulesOf(const std::string &family) {
    std::lock_guard<std::mutex> lock(registryMutex);
    std::vector<RuleObject> rules;
    const auto at = indexed.find(family);
    if (at == indexed.end()) {
        return rules;
    }
    rules.reserve(at->second.size());
    for (const auto &[key, slots] : at->second) {
        (void)key;
        rules.insert(rules.end(), slots.begin(), slots.end());
    }
    return rules;
}

std::vector<std::pair<std::string, RuleObject>> keyedRulesOf(const std::string &family) {
    std::lock_guard<std::mutex> lock(registryMutex);
    std::vector<std::pair<std::string, RuleObject>> rules;
    const auto at = indexed.find(family);
    if (at == indexed.end()) {
        return rules;
    }
    rules.reserve(at->second.size());
    for (const auto &[key, slots] : at->second) {
        // The key is `uri@arity`; the arity is also on the rule, so the URI is the key without it.
        const std::string uri = key.substr(0, key.rfind('@'));
        for (const RuleObject &rule : slots) {
            rules.emplace_back(uri, rule);
        }
    }
    return rules;
}

} // namespace camel::core
