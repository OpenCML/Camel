// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A compile-time value a parameterised type may take (design principles 5.4, 5.6): a number, which
 * a type function's body reads where an extent stands (`type Buf<T, constas n: int> = T[n]`), a
 * bool, which only a guard of a `match type` can read (`case f32 when wide => f32[8]`), or a
 * static value of a named kind, such as a rule set, which a type function a module computes reads
 * as a whole (`Match<[plus_ten, times_twenty]>`).
 *
 * It is not an `ExtentForm`: an extent is a length, and a length is a number, so a bool and a
 * static value have no place there. Two values are the same when their kind and their own value
 * are -- and a value is part of what a type function application says, so two applications that
 * give different values are two types (`TypeCallType::equals`).
 *
 * A value may also be a value parameter's *name* rather than a value, held by an application a
 * declaration writes before any call exists (`GradShape<F, const has_aux>` in the result type of
 * a function that takes `constas has_aux`, or `Match<rules>` in a signature whose `with` parameter
 * `rules` is the rule set a call gives): what the application says then is decided by the call
 * that binds the parameter, so the application waits for it with the name in place of the value
 * (design principles 5.4: a value enters a type through a value parameter, and which call it is
 * enters it at the call). Such a value is not a value a program can write: only a deferred
 * application holds one, and the call that resolves it replaces it with what it binds.
 */

#pragma once

#include <cstdint>
#include <string>

namespace camel::core::type {

struct TypeValue {
    enum class Kind : uint8_t { Int, Bool, Param, Static };

    Kind kind      = Kind::Int;
    int64_t number = 0;     // when `kind` is Int
    bool truth     = false; // when `kind` is Bool
    std::string parameter;  // when `kind` is Param: the name of the value parameter
    /// When `kind` is Static: the kind of static value (`RuleSet`), the identity that makes two
    /// values the same (a canonical key of its own), and what a report and a type print for it.
    /// The key is not the printed text: two rule sets can print in the order their source wrote
    /// and still be the same set, or print alike while naming different declarations.
    std::string staticKind;
    std::string staticKey;
    std::string staticText;

    static TypeValue ofInt(int64_t value) {
        TypeValue result;
        result.kind   = Kind::Int;
        result.number = value;
        return result;
    }

    static TypeValue ofBool(bool value) {
        TypeValue result;
        result.kind  = Kind::Bool;
        result.truth = value;
        return result;
    }

    /// The name of a `constas` parameter an application waits for (see the note above): what a
    /// declaration writes in its own result type, `GradShape<F, const has_aux>`, before a call
    /// binds the parameter.
    static TypeValue ofParam(const std::string &name) {
        TypeValue result;
        result.kind      = Kind::Param;
        result.parameter = name;
        return result;
    }

    /// A static value of a named kind: `std::string_view`-free strings are copied into the value
    /// so that a type built in perm space owns what it says. `key` is the canonical identity of
    /// the value; `text` is how it prints, when that differs from the key.
    static TypeValue
    ofStatic(const std::string &kind, const std::string &key, const std::string &text = {}) {
        TypeValue result;
        result.kind       = Kind::Static;
        result.staticKind = kind;
        result.staticKey  = key;
        result.staticText = text.empty() ? key : text;
        return result;
    }

    bool isInt() const { return kind == Kind::Int; }
    bool isBool() const { return kind == Kind::Bool; }
    bool isParam() const { return kind == Kind::Param; }
    bool isStatic() const { return kind == Kind::Static; }
    /// Whether the value is a number, a bool, or a static value rather than a name a call binds.
    bool isKnown() const { return isInt() || isBool() || isStatic(); }
    /// The value as a condition: a bool as it is, a number when it is not zero. A parameter name
    /// or a static value is not a condition, so it holds nothing.
    bool holds() const { return isBool() ? truth : (isInt() ? number != 0 : false); }
    /// What a report or a type that keeps the value prints: `4`, `true`, a static value's own
    /// text, and the name of the parameter an application waits for.
    std::string toString() const;
    bool operator==(const TypeValue &other) const;
};

} // namespace camel::core::type