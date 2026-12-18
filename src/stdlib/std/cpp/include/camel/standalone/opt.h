// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `T?`, `T!` and the error value in the programs std::cpp writes (design principles 3.9:
 * two built-in forms, each with one bit of tag; an error value is a fixed structure of kind,
 * message and the position where it was made).
 *
 * They are C++ values, not objects: a value of `T?` is the tag and a T, of `T!` the tag, a T and
 * an Error. What `??`, `!!`, `->` and the fixed patterns of `match` do with them is a branch
 * on the tag in the generated code; here are only the forms and their text.
 */

#pragma once

#include "camel/rt.h"

#include "camel/standalone/str.h"

#include <optional>
#include <utility>

namespace camel::standalone {

using namespace camel::rt;

/// The value of an expression of type `void` where one has to be kept (the payload of a `void!`).
struct Unit {
    bool operator==(const Unit &) const = default;
};

/// The built-in error structure (camel::core::type::errorType: kind, message, location).
struct Error {
    Str kind;
    Str message;
    Str location;
    bool operator==(const Error &) const = default;
};

/// `T?`: a T, or null.
template <typename T> class Opt {
  public:
    Opt() = default; // null
    Opt(T value) : has_(true), value_(std::move(value)) {}

    bool hasValue() const noexcept { return has_; }
    bool isNull() const noexcept { return !has_; }
    /// The payload; only read where the tag says there is one (as :op/tag_null_value).
    const T &value() const noexcept { return value_; }

    friend bool operator==(const Opt &a, const Opt &b) {
        return a.has_ == b.has_ && (!a.has_ || a.value_ == b.value_);
    }

  private:
    bool has_ = false;
    T value_{};
};

/// `value` as the standard optional that a runtime function of the standalone library takes: the
/// null of a `T?` is a disengaged optional and a value of it is the engaged one, so the two
/// representations meet here and nowhere else. A program's `T?` is `rt::Opt` (the form the
/// language's own operators read, camel/standalone/opt.h above), while a library function that
/// names a defaulted argument in its signature takes `std::optional`: the generated code crosses
/// from one to the other through this, rather than reading the tag at every call site.
template <typename T> std::optional<T> toOptional(const Opt<T> &value) {
    if (!value.hasValue()) {
        return std::nullopt;
    }
    return std::optional<T>(value.value());
}

/// `T!`: a T, or an Error.
template <typename T> class Fallible {
  public:
    Fallible() = default;
    Fallible(T value) : value_(std::move(value)) {}

    /// The failed value carrying `error` (`return error(...)` in a function declared `T!`, a
    /// failed parse, an `attempt` that caught a fault).
    static Fallible failure(Error error) {
        Fallible f;
        f.failed_ = true;
        f.error_  = std::move(error);
        return f;
    }

    bool failed() const noexcept { return failed_; }
    const T &value() const noexcept { return value_; }
    const Error &error() const noexcept { return error_; }

    friend bool operator==(const Fallible &a, const Fallible &b) {
        if (a.failed_ != b.failed_) {
            return false;
        }
        return a.failed_ ? a.error_ == b.error_ : a.value_ == b.value_;
    }

  private:
    bool failed_ = false;
    T value_{};
    Error error_;
};

/// A failed value of one `T!` as a failed value of another (`x -> f` passes the error on,
/// design principles 3.9). Only applied to a failed value.
template <typename To, typename From> To retag(const From &from) {
    return To::failure(from.error());
}

/// `error(kind, message)` (:op/error_new); the compiler adds the position as the third argument.
inline Error makeError(Str kind, Str message, Str location) {
    return Error{std::move(kind), std::move(message), std::move(location)};
}

} // namespace camel::standalone
