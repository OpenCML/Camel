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
 */

#pragma once

#include <cstdint>
#include <string>

namespace camel::core::type {

struct TypeValue {
    enum class Kind : uint8_t { Int, Bool };

    Kind kind      = Kind::Int;
    int64_t number = 0;     // when `kind` is Int
    bool truth     = false; // when `kind` is Bool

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

    bool isInt() const { return kind == Kind::Int; }
    bool isBool() const { return kind == Kind::Bool; }
    /// The value as a condition: a bool as it is, a number when it is not zero.
    bool holds() const { return isBool() ? truth : number != 0; }
    /// What a report or a type that keeps the value prints: `4`, `true`.
    std::string toString() const {
        return isBool() ? (truth ? std::string("true") : std::string("false"))
                        : std::to_string(number);
    }
    bool operator==(const TypeValue &other) const {
        return kind == other.kind && (isBool() ? truth == other.truth : number == other.number);
    }
};

} // namespace camel::core::type