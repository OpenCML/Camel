// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A compile-time value a parameterised type may take (design principles 5.4, 5.6): a number, which
 * a type function's body reads where an extent stands (`type Buf<T, constas n: int> = T[n]`), or a
 * bool, which only a guard of a `match type` can read (`case f32 when wide => f32[8]`).
 *
 * It is not an `ExtentForm`: an extent is a length, and a length is a number, so a bool has no
 * place there. Two values are the same when their kind and their own value are -- and a value is
 * part of what a type function application says, so two applications that give different values are
 * two types (`TypeCallType::equals`).
 *
 * A value may also be a `constas` parameter's *name* rather than a value, held by an application a
 * declaration writes before any call exists (`GradShape<F, const has_aux>` in the result type of a
 * function that takes `constas has_aux`): what the application says then is decided by the call
 * that binds the parameter, so the application waits for it with the name in place of the value
 * (design principles 5.4: a value enters a type through a `constas` parameter, and which call it
 * is enters it at the call). Such a value is not a value a program can write: only a deferred
 * application holds one, and the call that resolves it replaces it with what it binds.
 */

#pragma once

#include <cstdint>
#include <string>

namespace camel::core::type {

struct TypeValue {
    enum class Kind : uint8_t { Int, Bool, Param };

    Kind kind      = Kind::Int;
    int64_t number = 0;     // when `kind` is Int
    bool truth     = false; // when `kind` is Bool
    std::string parameter;  // when `kind` is Param: the name of the `constas` parameter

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

    bool isInt() const { return kind == Kind::Int; }
    bool isBool() const { return kind == Kind::Bool; }
    bool isParam() const { return kind == Kind::Param; }
    /// The value as a condition: a bool as it is, a number when it is not zero. A parameter name
    /// is not a value yet, so it holds nothing.
    bool holds() const { return isBool() ? truth : (isInt() ? number != 0 : false); }
    /// What a report or a type that keeps the value prints: `4`, `true`, and the name of the
    /// parameter an application waits for.
    std::string toString() const {
        if (isParam()) {
            return parameter;
        }
        return isBool() ? (truth ? std::string("true") : std::string("false"))
                        : std::to_string(number);
    }
    bool operator==(const TypeValue &other) const {
        if (kind != other.kind) {
            return false;
        }
        switch (kind) {
        case Kind::Int:
            return number == other.number;
        case Kind::Bool:
            return truth == other.truth;
        case Kind::Param:
            return parameter == other.parameter;
        }
        return false;
    }
};

} // namespace camel::core::type