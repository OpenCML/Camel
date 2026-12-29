// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operators that are calls of a function (see operator_names.h).
 */

#include "camel/core/operator_names.h"

#include <array>
#include <limits>
#include <unordered_map>

namespace camel::core {

namespace {

constexpr size_t kAny = std::numeric_limits<size_t>::max();

/// One overloadable form: the symbol with a number of parameters from `minParams` to
/// `maxParams` is a call of `group`.
struct OverloadableForm {
    std::string_view symbol;
    size_t minParams;
    size_t maxParams;
    std::string_view group;
};

// The binary operators, the unary ones, indexing (`m[i]`, `m[i, j]`: the indexed value and
// the indices), and `for` (the value the loop walks: one parameter, and its answer is what the
// loop reads round by round). `-` is both: one parameter is the negation, two the subtraction.
// `===` is the elementwise equality, its own group `__strict_eq__` (design principles 6.2): the
// group holds the scalar comparisons and the tensor module's array entry, and a program adds
// its own overload to it. `!==` is not a row here: it is built as `!(===)` and has no group of
// its own to overload (operator_names.h, whyNotOverloadable).
constexpr std::array<OverloadableForm, 23> kForms = {{
    {"+", 2, 2, "__add__"},     {"-", 2, 2, "__sub__"},         {"-", 1, 1, "__neg__"},
    {"*", 2, 2, "__mul__"},     {"/", 2, 2, "__div__"},         {"%", 2, 2, "__mod__"},
    {"^", 2, 2, "__pow__"},     {"@", 2, 2, "__mat__"},         {"==", 2, 2, "__eq__"},
    {"!=", 2, 2, "__neq__"},    {"===", 2, 2, "__strict_eq__"}, {"<", 2, 2, "__lt__"},
    {"<=", 2, 2, "__le__"},     {">", 2, 2, "__gt__"},          {">=", 2, 2, "__ge__"},
    {"&", 2, 2, "__and__"},     {"|", 2, 2, "__or__"},          {"!", 1, 1, "__not__"},
    {"~", 1, 1, "__inv__"},     {"[]", 2, kAny, "__idx__"},     {"for", 1, 1, "__iter__"},
    {"edit", 1, 1, "__edit__"}, {"commit", 2, 2, "__commit__"},
}};

/// A compound assignment `x op= y`: the group the language names the compound form with and the
/// plain operator it follows (design principles 6.2: `a += b` is `a = a + b`).
struct CompoundForm {
    std::string_view plainSymbol;
    std::string_view assignGroup;
    std::string_view plainGroup;
};

constexpr std::array<CompoundForm, 9> kCompound = {{
    {"+", "__assn_add__", "__add__"},
    {"-", "__assn_sub__", "__sub__"},
    {"*", "__assn_mul__", "__mul__"},
    {"/", "__assn_div__", "__div__"},
    {"%", "__assn_mod__", "__mod__"},
    {"@", "__assn_mat__", "__mat__"},
    {"^", "__assn_pow__", "__pow__"},
    {"&", "__assn_and__", "__and__"},
    {"|", "__assn_or__", "__or__"},
}};

const std::string_view *groupOfSymbol(std::string_view symbol) {
    for (const OverloadableForm &form : kForms) {
        if (form.symbol == symbol) {
            return &form.group;
        }
    }
    return nullptr;
}

bool isGroupOfSymbol(std::string_view group, std::string_view symbol) {
    const std::string_view *found = groupOfSymbol(symbol);
    return found != nullptr && !group.empty() && group == *found;
}

} // namespace

std::optional<std::string_view> binaryOperatorGroup(std::string_view symbol) {
    if (symbol == "=") {
        return kAssignmentGroup;
    }
    if (symbol.size() >= 2 && symbol.back() == '=' && symbol != "==" && symbol != "!=" &&
        symbol != "===" && symbol != "<=" && symbol != ">=") {
        const std::string_view plain = symbol.substr(0, symbol.size() - 1);
        for (const CompoundForm &form : kCompound) {
            if (form.plainSymbol == plain) {
                return form.assignGroup;
            }
        }
        return std::nullopt;
    }
    return overloadableOperatorGroup(symbol, 2);
}

std::optional<std::string_view> plainGroupOfCompoundAssignment(std::string_view group) {
    for (const CompoundForm &form : kCompound) {
        if (form.assignGroup == group) {
            return form.plainGroup;
        }
    }
    return std::nullopt;
}

std::optional<std::string_view>
overloadableOperatorGroup(std::string_view symbol, size_t paramCount) {
    for (const OverloadableForm &form : kForms) {
        if (form.symbol == symbol && paramCount >= form.minParams && paramCount <= form.maxParams) {
            return form.group;
        }
    }
    return std::nullopt;
}

std::string_view subscriptOperatorGroup() {
    // The symbol a program writes for the subscript, and the row of the one table that answers
    // which reserved name it is. Nothing else in the compiler states that name.
    constexpr std::string_view symbol = "[]";
    for (const OverloadableForm &form : kForms) {
        if (form.symbol == symbol) {
            return form.group;
        }
    }
    return {};
}

bool isSubscriptOperatorGroup(std::string_view group) {
    return !group.empty() && group == subscriptOperatorGroup();
}

const char *equalityOperatorGroup() {
    const std::string_view *group = groupOfSymbol("==");
    return group != nullptr ? group->data() : nullptr;
}

const char *inequalityOperatorGroup() {
    const std::string_view *group = groupOfSymbol("!=");
    return group != nullptr ? group->data() : nullptr;
}

const char *negationOperatorGroup() {
    const std::string_view *group = groupOfSymbol("!");
    return group != nullptr ? group->data() : nullptr;
}

const char *iterationOperatorGroup() {
    const std::string_view *group = groupOfSymbol("for");
    return group != nullptr ? group->data() : nullptr;
}

bool isEqualityOperatorGroup(std::string_view group) { return isGroupOfSymbol(group, "=="); }

bool isInequalityOperatorGroup(std::string_view group) { return isGroupOfSymbol(group, "!="); }

bool isNegationOperatorGroup(std::string_view group) { return isGroupOfSymbol(group, "!"); }

std::optional<std::string_view> whyNotOverloadable(std::string_view symbol) {
    // `!=` is an operator of the program, but it follows `==` (design principles 6.3):
    // an overload of `==` gives it, so that the two cannot disagree. Its group stays in
    // kForms, where the compiler looks it up to apply that overload.
    if (symbol == "!=") {
        return "it follows an overload of '==': 'a != b' is '!(a == b)' with that overload, so "
               "the two cannot disagree";
    }
    // `!==` follows `===` the same way (design principles 6.2, 6.3): an overload of `===` gives
    // it. It has no row in kForms: the construction tree builds `a !== b` as `!(a === b)`
    // (gct/builder_expr.cpp), so no call names a group of `!==`.
    if (symbol == "!==") {
        return "it follows an overload of '===': 'a !== b' is '!(a === b)' with that overload, "
               "so the two cannot disagree";
    }
    for (const OverloadableForm &form : kForms) {
        if (form.symbol == symbol) {
            return std::nullopt;
        }
    }
    static const std::unordered_map<std::string_view, std::string_view> reasons = {
        {"&&",
         "it is a branch, 'a && b' is 'if a then b else false', whose right side is "
         "evaluated only when needed"},
        {"||",
         "it is a branch, 'a || b' is 'if a then true else b', whose right side is "
         "evaluated only when needed"},
        {"??", "it is a branch on whether the value on its left is null"},
        {"!!", "it is a branch on whether the value on its left is an error"},
        {"->", "it passes the value on its left to the function on its right"},
        {"..", "it composes two functions"},
        {"=", "assignment binds a variable to a value"},
        {".", "it reads a field"},
        {"=>", "it is not an operator"},
    };
    if (const auto it = reasons.find(symbol); it != reasons.end()) {
        return it->second;
    }
    // A compound assignment follows its plain operator.
    if (symbol.size() >= 2 && symbol.back() == '=') {
        const std::string_view plain = symbol.substr(0, symbol.size() - 1);
        for (const CompoundForm &form : kCompound) {
            if (form.plainSymbol == plain) {
                static thread_local std::string reason;
                reason = "a compound assignment is the assignment of the plain operator: 'a " +
                         std::string(symbol) + " b' is 'a = a " + std::string(plain) +
                         " b', so it follows an overload of '" + std::string(plain) + "'";
                return reason;
            }
        }
    }
    return "it is not an operator that is a call of a function";
}

std::string_view arityOf(std::string_view symbol) {
    if (symbol == "-") {
        return "one parameter (negation) or two (subtraction)";
    }
    if (symbol == "[]") {
        return "two or more parameters (the indexed value and the indices)";
    }
    for (const OverloadableForm &form : kForms) {
        if (form.symbol == symbol) {
            return form.minParams == 1 ? "one parameter" : "two parameters";
        }
    }
    return {};
}

bool isOverloadableOperatorGroup(std::string_view group) {
    for (const OverloadableForm &form : kForms) {
        if (form.group == group) {
            return true;
        }
    }
    return false;
}

bool isNumericArrayOperatorGroup(std::string_view group) {
    static constexpr std::array<std::string_view, 13> kGroups = {
        "__add__",
        "__sub__",
        "__mul__",
        "__div__",
        "__mod__",
        "__pow__",
        "__neg__",
        "__lt__",
        "__le__",
        "__gt__",
        "__ge__",
        "__strict_eq__",
        "__strict_neq__",
    };
    for (const std::string_view member : kGroups) {
        if (member == group) {
            return true;
        }
    }
    return false;
}

const char *operatorSymbolOf(std::string_view group) {
    // Built from the tables above: the plain forms, the compound assignments (the plain
    // symbol and `=`), and the few names that are not overloadable forms.
    static const std::unordered_map<std::string_view, std::string> symbols = [] {
        std::unordered_map<std::string_view, std::string> map = {
            {kAssignmentGroup, "="},
            {"__strict_neq__", "!=="},
        };
        for (const OverloadableForm &form : kForms) {
            map.emplace(form.group, std::string(form.symbol));
        }
        for (const CompoundForm &form : kCompound) {
            map.emplace(form.assignGroup, std::string(form.plainSymbol) + "=");
        }
        return map;
    }();
    const auto it = symbols.find(group);
    return it == symbols.end() ? nullptr : it->second.c_str();
}

std::string displayNameOf(std::string_view name) {
    if (isOverloadableOperatorGroup(name)) {
        return std::string("operator ") + operatorSymbolOf(name);
    }
    return std::string(name);
}

} // namespace camel::core
