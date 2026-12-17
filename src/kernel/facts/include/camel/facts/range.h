// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `core.range`: an interval for the numeric value one node produces.
 *
 * The kind is an ordinary value fact of the store: anchored on one node, derived, with the
 * compute/join/meet/top laws that let the shared program solver propagate it across parameters and
 * calls. It adds no store and no second fixed point. The transfer it performs is stated by the
 * operator table (`RangeTransfer`): arithmetic, the min/max and floor/truncating integer divisions
 * and remainders that the table declares, bitwise and shifting operations, and scalar numeric
 * conversions. An operation the table does not declare, or whose bounds cannot be derived, is
 * `all()`. A while/for state is joined from its initial value and the body's next value, and the
 * body's state port is narrowed by the loop condition. A loop node anchors the range of that state
 * even where the loop delivers it as a stream or a sequence, so the fact on the loop is the range
 * of the states it hands on. Ordering comparisons declared in the table (`RangeComparison`)
 * likewise narrow a branch arm or a loop state by the condition that selects it; shared nodes keep
 * the range their own definition gives them.
 *
 * `Interval` covers `i32`, `i64`, `f32` and `f64`. Integer bounds are exact `i64` values; a result
 * that does not fit the node's integer type is the top. Floating bounds are stored as `double` but
 * are always values of the node's own float type, rounded outward when an operation needs it.
 * `all()` is the top value and `empty()` the bottom `meet` returns when two ranges do not overlap;
 * both are values of the kind, so the shared solver can store "no information" as an answer.
 *
 * A node whose type is not a scalar number has no fact, except a loop node whose single scalar
 * state it anchors and a `Range` value, whose fact is the integer domain of the elements it names.
 * A scalar numeric node of an unsupported family (`f16`, `bf16`, a complex number) and a numeric
 * aggregate are the top, because the value is numeric but outside the interval domain. A `Data`
 * node is a point interval when it holds a constant; a parameter and a call result are the joins
 * the shared solver already performs.
 */

#pragma once

#include "camel/facts/facts.h"

#include <cstdint>
#include <optional>
#include <string>

namespace camel::facts {

/// The scalar domain an `Interval` describes. Bounds of an integer domain are in `lo`/`hi`; bounds
/// of a floating domain are in `flo`/`fhi` and belong to that float type.
enum class IntervalDomain : std::uint8_t {
    Int32   = 0,
    Int64   = 1,
    Float32 = 2,
    Float64 = 3,
};

/// A closed interval, the top, or the empty set. `top` and `bottom` are disjoint; the other fields
/// are the bound and have no meaning when either is set.
struct Interval {
    IntervalDomain domain = IntervalDomain::Int64;
    bool top              = false;
    bool bottom           = false;
    std::int64_t lo       = 0;
    std::int64_t hi       = 0;
    double flo            = 0.0;
    double fhi            = 0.0;

    /// The top: every value the domain can hold, and what an unrefinable value is worth.
    static Interval all() {
        Interval value;
        value.top = true;
        return value;
    }
    /// The bottom: no value at all. `meet` of two ranges that do not overlap.
    static Interval empty() {
        Interval value;
        value.bottom = true;
        return value;
    }

    bool isTop() const { return top; }
    bool isEmpty() const { return bottom; }

    bool operator==(const Interval &) const = default;
};

/// The kind `core.range`.
KindId rangeKind();

/// The range fact of `node` in `graph`, if the node has one. A node with no fact (its type is
/// neither numeric nor a `Range` value) and a node whose answer could not be solved both come back
/// empty; callers that need to tell those apart read the store directly.
std::optional<Interval> rangeOf(Store &store, const graph::Graph &graph, NodeId node);

} // namespace camel::facts