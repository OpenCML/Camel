// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `core.range`: how an interval is computed, joined, met and widened, and how a node's value
 * transfers through the operators whose range transfer the operator table declares.
 *
 * The registration is an ordinary value kind: the shared solver in `program.cpp` runs the fixed
 * point across parameters, calls and pass-through nodes. This file computes a node's own value
 * from its operands (or from a loop's initial state and body), states the lattice laws, and
 * widens a range that keeps moving. Nothing else has a cache or a solver of its own.
 */

#include "camel/facts/range.h"

#include "camel/core/loop_kind.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/facts/registration.h"
#include "camel/graph/graph_view.h"
#include "camel/utils/number_text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace camel::facts {

namespace {

using camel::core::LoopKind;
using camel::core::sem::RangeComparison;
using camel::core::sem::RangeTransfer;
using camel::core::type::TypeCode;

constexpr std::int64_t kInt32Min = std::numeric_limits<std::int32_t>::min();
constexpr std::int64_t kInt32Max = std::numeric_limits<std::int32_t>::max();
constexpr std::int64_t kInt64Min = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t kInt64Max = std::numeric_limits<std::int64_t>::max();

// ---- the lattice -------------------------------------------------------------------------------

/// A scalar number the interval domain covers, a numeric value it does not (f16, bf16, a complex
/// number, a numeric aggregate), a `Range` value whose elements are integers, or a node with no
/// range fact at all.
enum class RangeType { None, Scalar, Numeric, RangeValue };

/// Whether `type` is the record `Range`: the three fields the range type is defined by, with the
/// two ends optional integers and the step an integer. The recognition is by the shape and not by
/// the name, because a value of that shape is what the operations that read a range understand.
bool isRangeValueType(const camel::core::type::Type *type) {
    if (type == nullptr || type->code() != TypeCode::Struct) {
        return false;
    }
    const auto *record = static_cast<const camel::core::type::StructType *>(type);
    if (record->size() != 3) {
        return false;
    }
    const std::optional<std::size_t> start = record->findField("start");
    const std::optional<std::size_t> stop  = record->findField("stop");
    const std::optional<std::size_t> step  = record->findField("step");
    if (!start || !stop || !step) {
        return false;
    }
    const auto nullableInteger = [&](std::size_t index) {
        const camel::core::type::Type *field = record->typeAt(index);
        if (field == nullptr || field->code() != TypeCode::Tuple) {
            return false;
        }
        const auto *tagged = static_cast<const camel::core::type::TupleType *>(field);
        return tagged->isNullable() && tagged->payloadType() != nullptr &&
               tagged->payloadType()->code() == TypeCode::Int64;
    };
    return nullableInteger(*start) && nullableInteger(*stop) && record->typeAt(*step) != nullptr &&
           record->typeAt(*step)->code() == TypeCode::Int64;
}

RangeType rangeTypeOf(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return RangeType::None;
    }
    if (isRangeValueType(type)) {
        return RangeType::RangeValue;
    }
    switch (type->code()) {
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::Float32:
    case TypeCode::Float64:
        return RangeType::Scalar;
    case TypeCode::BFloat16:
    case TypeCode::Float16:
    case TypeCode::Complex64:
    case TypeCode::Complex128:
        return RangeType::Numeric;
    default:
        break;
    }
    return camel::core::type::isNumericArrayType(type) ? RangeType::Numeric : RangeType::None;
}

std::optional<IntervalDomain> intervalDomainOf(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return std::nullopt;
    }
    switch (type->code()) {
    case TypeCode::Int32:
        return IntervalDomain::Int32;
    case TypeCode::Int64:
        return IntervalDomain::Int64;
    case TypeCode::Float32:
        return IntervalDomain::Float32;
    case TypeCode::Float64:
        return IntervalDomain::Float64;
    default:
        return std::nullopt;
    }
}

Interval pointInt(IntervalDomain domain, std::int64_t value) {
    Interval result;
    result.domain = domain;
    result.lo     = value;
    result.hi     = value;
    return result;
}

Interval pointFloat(IntervalDomain domain, double value) {
    Interval result;
    result.domain = domain;
    result.flo    = value;
    result.fhi    = value;
    return result;
}

Interval floatRange(IntervalDomain domain, double lower, double upper) {
    if (!std::isfinite(lower) || !std::isfinite(upper) || lower > upper) {
        return Interval::all();
    }
    Interval result;
    result.domain = domain;
    result.flo    = lower;
    result.fhi    = upper;
    return result;
}

std::optional<Interval> joinRanges(const Interval &left, const Interval &right) {
    if (left.top || right.top) {
        return Interval::all();
    }
    if (left.bottom) {
        return right;
    }
    if (right.bottom) {
        return left;
    }
    if (left.domain != right.domain) {
        return Interval::all();
    }
    switch (left.domain) {
    case IntervalDomain::Int32:
    case IntervalDomain::Int64: {
        Interval result;
        result.domain = left.domain;
        result.lo     = std::min(left.lo, right.lo);
        result.hi     = std::max(left.hi, right.hi);
        return result;
    }
    case IntervalDomain::Float32:
    case IntervalDomain::Float64: {
        Interval result;
        result.domain = left.domain;
        result.flo    = std::min(left.flo, right.flo);
        result.fhi    = std::max(left.fhi, right.fhi);
        return result;
    }
    }
    return Interval::all();
}

std::optional<Interval> meetRanges(const Interval &left, const Interval &right) {
    if (left.top) {
        return right;
    }
    if (right.top) {
        return left;
    }
    if (left.bottom || right.bottom || left.domain != right.domain) {
        return Interval::empty();
    }
    switch (left.domain) {
    case IntervalDomain::Int32:
    case IntervalDomain::Int64: {
        const std::int64_t lo = std::max(left.lo, right.lo);
        const std::int64_t hi = std::min(left.hi, right.hi);
        if (lo > hi) {
            return Interval::empty();
        }
        Interval result;
        result.domain = left.domain;
        result.lo     = lo;
        result.hi     = hi;
        return result;
    }
    case IntervalDomain::Float32:
    case IntervalDomain::Float64: {
        const double lo = std::max(left.flo, right.flo);
        const double hi = std::min(left.fhi, right.fhi);
        if (lo > hi) {
            return Interval::empty();
        }
        Interval result;
        result.domain = left.domain;
        result.flo    = lo;
        result.fhi    = hi;
        return result;
    }
    }
    return Interval::empty();
}

/// A widening that keeps a growing bound and turns every growth into the top. The solver has
/// already applied `join`, so the candidate is a superset of the previous value; a bound that
/// moves at all is one whose values keep growing around the loop.
std::optional<Interval> widenRanges(const Interval &previous, const Interval &candidate) {
    if (previous.top || candidate.top) {
        return Interval::all();
    }
    if (previous.bottom) {
        return candidate;
    }
    if (candidate.bottom) {
        return previous;
    }
    if (previous.domain != candidate.domain) {
        return Interval::all();
    }
    switch (previous.domain) {
    case IntervalDomain::Int32:
    case IntervalDomain::Int64:
        if (candidate.lo < previous.lo && candidate.hi > previous.hi) {
            return Interval::all();
        }
        if (candidate.lo < previous.lo) {
            Interval result = previous;
            result.lo       = previous.domain == IntervalDomain::Int32 ? kInt32Min : kInt64Min;
            return result;
        }
        if (candidate.hi > previous.hi) {
            Interval result = previous;
            result.hi       = previous.domain == IntervalDomain::Int32 ? kInt32Max : kInt64Max;
            return result;
        }
        return previous;
    case IntervalDomain::Float32:
    case IntervalDomain::Float64:
        if (candidate.flo < previous.flo || candidate.fhi > previous.fhi) {
            return Interval::all();
        }
        return previous;
    }
    return Interval::all();
}

/// The descending law of the kind: a narrowed value is the intersection of the widened value and
/// the value the operands give at the fixed point. A null `previous` is the solver's top, and a
/// null or top `candidate` says nothing below it.
std::optional<Interval> narrowRanges(const Interval &previous, const Interval &candidate) {
    if (previous.top) {
        return candidate;
    }
    if (previous.bottom || candidate.bottom || previous.domain != candidate.domain) {
        return previous;
    }
    const std::optional<Interval> met = meetRanges(previous, candidate);
    return met ? *met : previous;
}

std::string printRange(const Interval &range) {
    if (range.top) {
        return "all";
    }
    if (range.bottom) {
        return "empty";
    }
    switch (range.domain) {
    case IntervalDomain::Int32:
    case IntervalDomain::Int64:
        return std::format("[{}, {}]", range.lo, range.hi);
    case IntervalDomain::Float32:
        return std::format(
            "[{}, {}]",
            camel::utils::floatText(static_cast<float>(range.flo)),
            camel::utils::floatText(static_cast<float>(range.fhi)));
    case IntervalDomain::Float64:
        return std::format(
            "[{}, {}]",
            camel::utils::floatText(range.flo),
            camel::utils::floatText(range.fhi));
    }
    return "all";
}

// ---- integer transfer --------------------------------------------------------------------------

bool fitsInt(IntervalDomain domain, std::int64_t lo, std::int64_t hi) {
    if (lo > hi) {
        return false;
    }
    if (domain == IntervalDomain::Int32) {
        return lo >= kInt32Min && hi <= kInt32Max;
    }
    return true;
}

bool addInt(std::int64_t a, std::int64_t b, std::int64_t &out) {
    if ((b > 0 && a > kInt64Max - b) || (b < 0 && a < kInt64Min - b)) {
        return false;
    }
    out = a + b;
    return true;
}

bool subInt(std::int64_t a, std::int64_t b, std::int64_t &out) {
    if ((b > 0 && a < kInt64Min + b) || (b < 0 && a > kInt64Max + b)) {
        return false;
    }
    out = a - b;
    return true;
}

bool mulInt(std::int64_t a, std::int64_t b, std::int64_t &out) {
    if (a == 0 || b == 0) {
        out = 0;
        return true;
    }
    if (a == -1 && b == kInt64Min) {
        return false;
    }
    if (b == -1 && a == kInt64Min) {
        return false;
    }
    if (a > 0) {
        if (b > 0) {
            if (a > kInt64Max / b) {
                return false;
            }
        } else {
            if (b < kInt64Min / a) {
                return false;
            }
        }
    } else {
        if (b > 0) {
            if (a < kInt64Min / b) {
                return false;
            }
        } else {
            if (a < kInt64Max / b) {
                return false;
            }
        }
    }
    out = a * b;
    return true;
}

Interval intRange(IntervalDomain domain, std::int64_t lo, std::int64_t hi) {
    if (lo > hi || !fitsInt(domain, lo, hi)) {
        return Interval::all();
    }
    Interval result;
    result.domain = domain;
    result.lo     = lo;
    result.hi     = hi;
    return result;
}

/// The integer bounds of a known range, widened to the integer type the element domain uses.
bool integerBounds(const Interval &range, std::int64_t &lo, std::int64_t &hi) {
    if (range.top || range.bottom) {
        return false;
    }
    if (range.domain != IntervalDomain::Int32 && range.domain != IntervalDomain::Int64) {
        return false;
    }
    lo = range.lo;
    hi = range.hi;
    return true;
}

/// The elements of a closed range built from its two ends and its step: an over-approximation of
/// the integers `start, start + step, ...` up to, not including, `stop`. A positive step reaches
/// from the smallest start up to one below the largest stop; a negative one from one above the
/// smallest stop up to the largest start. The step must be one known moving integer: a range whose
/// step can be zero or whose direction is not known is the top, because the operation faults or
/// its order of elements is not decided.
Interval closedRangeElements(const Interval &start, const Interval &stop, const Interval &step) {
    std::int64_t startLo = 0;
    std::int64_t startHi = 0;
    std::int64_t stopLo  = 0;
    std::int64_t stopHi  = 0;
    std::int64_t stepLo  = 0;
    std::int64_t stepHi  = 0;
    if (!integerBounds(start, startLo, startHi) || !integerBounds(stop, stopLo, stopHi) ||
        !integerBounds(step, stepLo, stepHi) || stepLo != stepHi || stepLo == 0) {
        return Interval::all();
    }
    if (stepLo > 0) {
        if (startLo >= stopHi) {
            return Interval::empty();
        }
        return intRange(IntervalDomain::Int64, startLo, stopHi - 1);
    }
    if (startHi <= stopLo) {
        return Interval::empty();
    }
    return intRange(IntervalDomain::Int64, stopLo + 1, startHi);
}

/// The element domain of a `Range` value that is held as a constant record (`Data`): the same
/// closed-range reading as the constructors, from the record's own three fields. An open end has
/// no element domain, and a record that is not the three-field shape is the top.
Interval rangeConstantElements(slot_t constant) {
    const auto *record = camel::core::rtdata::fromSlot<::Struct *>(constant);
    if (record == nullptr || record->size() != 3) {
        return Interval::all();
    }
    const slot_t startSlot = record->slotAt(0);
    const slot_t stopSlot  = record->slotAt(1);
    if (startSlot == NullSlot || stopSlot == NullSlot) {
        return Interval::all();
    }
    const std::int64_t start = camel::core::rtdata::fromSlot<std::int64_t>(
        camel::core::rtdata::nullablePayload(startSlot));
    const std::int64_t stop =
        camel::core::rtdata::fromSlot<std::int64_t>(camel::core::rtdata::nullablePayload(stopSlot));
    const std::int64_t step = camel::core::rtdata::fromSlot<std::int64_t>(record->slotAt(2));
    return closedRangeElements(
        pointInt(IntervalDomain::Int64, start),
        pointInt(IntervalDomain::Int64, stop),
        pointInt(IntervalDomain::Int64, step));
}

/// The integers a counted loop over the interval `from..to` hands its element: `from` through
/// `to - 1`, the element being `from + round`. An interval that ends where it starts or below it
/// gives no element.
Interval intervalLoopElements(const Interval &from, const Interval &to) {
    std::int64_t fromLo = 0;
    std::int64_t fromHi = 0;
    std::int64_t toLo   = 0;
    std::int64_t toHi   = 0;
    if (!integerBounds(from, fromLo, fromHi) || !integerBounds(to, toLo, toHi)) {
        return Interval::all();
    }
    (void)fromHi;
    (void)toLo;
    if (fromLo >= toHi) {
        return Interval::empty();
    }
    return intRange(IntervalDomain::Int64, fromLo, toHi - 1);
}

bool isPointRange(const Interval &range) {
    return !range.top && !range.bottom && range.lo == range.hi;
}

bool floorDivide(std::int64_t a, std::int64_t b, std::int64_t &out) {
    if (b == 0 || (a == kInt64Min && b == -1)) {
        return false;
    }
    std::int64_t quotient        = a / b;
    const std::int64_t remainder = a % b;
    if (remainder != 0 && ((remainder < 0) != (b < 0))) {
        --quotient;
    }
    out = quotient;
    return true;
}

std::int64_t floorRemainder(std::int64_t a, std::int64_t b) {
    if (a == kInt64Min && b == -1) {
        return 0;
    }
    std::int64_t remainder = a % b;
    if (remainder != 0 && ((remainder < 0) != (b < 0))) {
        remainder += b;
    }
    return remainder;
}

/// The smallest number of the form 2^k - 1 that holds every bit of a nonnegative value in the
/// domain, or the domain's largest nonnegative value when the value fills every bit.
std::int64_t nonnegativeMask(std::int64_t value, IntervalDomain domain) {
    if (value <= 0) {
        return 0;
    }
    const std::uint64_t positive = static_cast<std::uint64_t>(value);
    std::uint64_t mask           = 1;
    while (mask <= positive) {
        mask <<= 1;
        if (mask == 0) {
            return domain == IntervalDomain::Int32 ? kInt32Max : kInt64Max;
        }
    }
    const std::uint64_t result = mask - 1;
    const std::uint64_t bound  = domain == IntervalDomain::Int32
                                     ? static_cast<std::uint64_t>(kInt32Max)
                                     : static_cast<std::uint64_t>(kInt64Max);
    return static_cast<std::int64_t>(std::min(result, bound));
}

/// `x << count` or `x >> count` for a constant count in the domain's width. The result is the top
/// when the count is outside the width or a left shift may wrap out of the domain.
Interval
applyShift(IntervalDomain domain, const Interval &left, std::int64_t count, bool leftShift) {
    if (left.top || left.bottom || left.lo > left.hi) {
        return Interval::all();
    }
    const std::int64_t width = domain == IntervalDomain::Int32 ? 32 : 64;
    if (count < 0 || count >= width) {
        return Interval::all();
    }
    if (count == 0) {
        return intRange(domain, left.lo, left.hi);
    }
    if (!leftShift) {
        return intRange(domain, left.lo >> count, left.hi >> count);
    }
    if (count >= 63) {
        return left.lo == 0 && left.hi == 0 ? intRange(domain, 0, 0) : Interval::all();
    }
    const std::int64_t factor = static_cast<std::int64_t>(std::uint64_t{1} << count);
    std::int64_t lo           = 0;
    std::int64_t hi           = 0;
    if (!mulInt(left.lo, factor, lo) || !mulInt(left.hi, factor, hi) || !fitsInt(domain, lo, hi)) {
        return Interval::all();
    }
    return intRange(domain, lo, hi);
}

Interval applyIntTransfer(
    RangeTransfer transfer, IntervalDomain domain, const Interval &left, const Interval *right) {
    if (left.top || left.bottom || left.lo > left.hi) {
        return Interval::all();
    }
    if (right != nullptr && (right->top || right->bottom || right->lo > right->hi)) {
        return Interval::all();
    }
    switch (transfer) {
    case RangeTransfer::Add: {
        if (right == nullptr) {
            return Interval::all();
        }
        std::int64_t lo = 0;
        std::int64_t hi = 0;
        if (!addInt(left.lo, right->lo, lo) || !addInt(left.hi, right->hi, hi) ||
            !fitsInt(domain, lo, hi)) {
            return Interval::all();
        }
        Interval result;
        result.domain = domain;
        result.lo     = lo;
        result.hi     = hi;
        return result;
    }
    case RangeTransfer::Sub: {
        if (right == nullptr) {
            return Interval::all();
        }
        std::int64_t lo = 0;
        std::int64_t hi = 0;
        if (!subInt(left.lo, right->hi, lo) || !subInt(left.hi, right->lo, hi) ||
            !fitsInt(domain, lo, hi)) {
            return Interval::all();
        }
        Interval result;
        result.domain = domain;
        result.lo     = lo;
        result.hi     = hi;
        return result;
    }
    case RangeTransfer::Mul: {
        if (right == nullptr) {
            return Interval::all();
        }
        const std::int64_t a[2] = {left.lo, left.hi};
        const std::int64_t b[2] = {right->lo, right->hi};
        std::int64_t lo         = kInt64Max;
        std::int64_t hi         = kInt64Min;
        for (const std::int64_t x : a) {
            for (const std::int64_t y : b) {
                std::int64_t product = 0;
                if (!mulInt(x, y, product)) {
                    return Interval::all();
                }
                lo = std::min(lo, product);
                hi = std::max(hi, product);
            }
        }
        if (!fitsInt(domain, lo, hi)) {
            return Interval::all();
        }
        Interval result;
        result.domain = domain;
        result.lo     = lo;
        result.hi     = hi;
        return result;
    }
    case RangeTransfer::Neg: {
        if (left.lo == kInt64Min) {
            return Interval::all();
        }
        const std::int64_t lo = -left.hi;
        const std::int64_t hi = -left.lo;
        if (!fitsInt(domain, lo, hi)) {
            return Interval::all();
        }
        Interval result;
        result.domain = domain;
        result.lo     = lo;
        result.hi     = hi;
        return result;
    }
    case RangeTransfer::Abs: {
        const std::int64_t domainMin = domain == IntervalDomain::Int32 ? kInt32Min : kInt64Min;
        if (left.lo <= domainMin) {
            // The absolute value of the smallest integer is not representable in the domain.
            return Interval::all();
        }
        std::int64_t lo = 0;
        std::int64_t hi = 0;
        if (left.lo >= 0) {
            lo = left.lo;
            hi = left.hi;
        } else if (left.hi <= 0) {
            lo = -left.hi;
            hi = -left.lo;
        } else {
            lo = 0;
            hi = std::max(-left.lo, left.hi);
        }
        if (!fitsInt(domain, lo, hi)) {
            return Interval::all();
        }
        Interval result;
        result.domain = domain;
        result.lo     = lo;
        result.hi     = hi;
        return result;
    }
    case RangeTransfer::Min: {
        if (right == nullptr) {
            return Interval::all();
        }
        return intRange(domain, std::min(left.lo, right->lo), std::min(left.hi, right->hi));
    }
    case RangeTransfer::Max: {
        if (right == nullptr) {
            return Interval::all();
        }
        return intRange(domain, std::max(left.lo, right->lo), std::max(left.hi, right->hi));
    }
    case RangeTransfer::Div: {
        if (right == nullptr || (right->lo <= 0 && right->hi >= 0)) {
            return Interval::all();
        }
        std::int64_t lo = kInt64Max;
        std::int64_t hi = kInt64Min;
        for (const std::int64_t x : {left.lo, left.hi}) {
            for (const std::int64_t y : {right->lo, right->hi}) {
                if (x == kInt64Min && y == -1) {
                    return Interval::all();
                }
                const std::int64_t quotient = x / y;
                lo                          = std::min(lo, quotient);
                hi                          = std::max(hi, quotient);
            }
        }
        return intRange(domain, lo, hi);
    }
    case RangeTransfer::Mod: {
        if (right == nullptr || (right->lo <= 0 && right->hi >= 0)) {
            return Interval::all();
        }
        if (isPointRange(left) && isPointRange(*right)) {
            std::int64_t remainder = 0;
            if (left.lo == kInt64Min && right->lo == -1) {
                remainder = 0;
            } else {
                remainder = left.lo % right->lo;
            }
            return intRange(domain, remainder, remainder);
        }
        if (left.lo == 0 && left.hi == 0) {
            return intRange(domain, 0, 0);
        }
        if (right->lo == kInt64Min) {
            return Interval::all();
        }
        const std::int64_t maxAbs =
            std::max(right->hi > 0 ? right->hi : std::int64_t{0}, right->lo < 0 ? -right->lo : 0);
        if (maxAbs <= 0) {
            return Interval::all();
        }
        const std::int64_t magnitude = maxAbs - 1;
        if (left.lo >= 0) {
            return intRange(domain, 0, magnitude);
        }
        if (left.hi <= 0) {
            return intRange(domain, -magnitude, 0);
        }
        return intRange(domain, -magnitude, magnitude);
    }
    case RangeTransfer::FloorDiv: {
        if (right == nullptr || (right->lo <= 0 && right->hi >= 0)) {
            return Interval::all();
        }
        std::int64_t lo = kInt64Max;
        std::int64_t hi = kInt64Min;
        for (const std::int64_t x : {left.lo, left.hi}) {
            for (const std::int64_t y : {right->lo, right->hi}) {
                std::int64_t quotient = 0;
                if (!floorDivide(x, y, quotient)) {
                    return Interval::all();
                }
                lo = std::min(lo, quotient);
                hi = std::max(hi, quotient);
            }
        }
        return intRange(domain, lo, hi);
    }
    case RangeTransfer::FloorMod: {
        if (right == nullptr || (right->lo <= 0 && right->hi >= 0)) {
            return Interval::all();
        }
        if (isPointRange(left) && isPointRange(*right)) {
            const std::int64_t remainder = floorRemainder(left.lo, right->lo);
            return intRange(domain, remainder, remainder);
        }
        if (left.lo == 0 && left.hi == 0) {
            return intRange(domain, 0, 0);
        }
        if (right->lo > 0) {
            return intRange(domain, 0, right->hi - 1);
        }
        if (right->lo == kInt64Min) {
            return Interval::all();
        }
        return intRange(domain, -(-right->lo - 1), 0);
    }
    case RangeTransfer::BitAnd: {
        if (right == nullptr) {
            return Interval::all();
        }
        if (isPointRange(left) && isPointRange(*right)) {
            return intRange(domain, left.lo & right->lo, left.lo & right->lo);
        }
        if ((isPointRange(left) && left.lo == 0) || (isPointRange(*right) && right->lo == 0)) {
            return intRange(domain, 0, 0);
        }
        if (left.lo >= 0 && right->lo >= 0) {
            return intRange(domain, 0, std::min(left.hi, right->hi));
        }
        if (left.lo >= 0) {
            return intRange(domain, 0, nonnegativeMask(left.hi, domain));
        }
        if (right->lo >= 0) {
            return intRange(domain, 0, nonnegativeMask(right->hi, domain));
        }
        return Interval::all();
    }
    case RangeTransfer::BitOr: {
        if (right == nullptr) {
            return Interval::all();
        }
        if (isPointRange(left) && isPointRange(*right)) {
            return intRange(domain, left.lo | right->lo, left.lo | right->lo);
        }
        if (isPointRange(left) && left.lo == 0) {
            return intRange(domain, right->lo, right->hi);
        }
        if (isPointRange(*right) && right->lo == 0) {
            return intRange(domain, left.lo, left.hi);
        }
        if (left.lo >= 0 && right->lo >= 0) {
            return intRange(
                domain,
                std::max(left.lo, right->lo),
                nonnegativeMask(std::max(left.hi, right->hi), domain));
        }
        return Interval::all();
    }
    case RangeTransfer::BitXor: {
        if (right == nullptr) {
            return Interval::all();
        }
        if (isPointRange(left) && isPointRange(*right)) {
            return intRange(domain, left.lo ^ right->lo, left.lo ^ right->lo);
        }
        if (isPointRange(left) && left.lo == 0) {
            return intRange(domain, right->lo, right->hi);
        }
        if (isPointRange(*right) && right->lo == 0) {
            return intRange(domain, left.lo, left.hi);
        }
        if (left.lo >= 0 && right->lo >= 0) {
            return intRange(domain, 0, nonnegativeMask(std::max(left.hi, right->hi), domain));
        }
        return Interval::all();
    }
    case RangeTransfer::Shl:
    case RangeTransfer::Shr:
        // The shift count is a with-argument, not an ordinary operand; `computeRange` reads it.
        return Interval::all();
    case RangeTransfer::Cast:
        // A conversion changes the domain and is read from the node's type; `computeRange` does it.
        return Interval::all();
    case RangeTransfer::None:
        break;
    }
    return Interval::all();
}

// ---- floating transfer -------------------------------------------------------------------------

/// Rounds a real value down to the nearest f32 (as a double).
double downToFloat32(double value) {
    if (!std::isfinite(value)) {
        return value;
    }
    float rounded = static_cast<float>(value);
    if (static_cast<double>(rounded) > value) {
        rounded = std::nextafter(rounded, -std::numeric_limits<float>::infinity());
    }
    return static_cast<double>(rounded);
}

/// Rounds a real value up to the nearest f32 (as a double).
double upToFloat32(double value) {
    if (!std::isfinite(value)) {
        return value;
    }
    float rounded = static_cast<float>(value);
    if (static_cast<double>(rounded) < value) {
        rounded = std::nextafter(rounded, std::numeric_limits<float>::infinity());
    }
    return static_cast<double>(rounded);
}

struct ExactDouble {
    double rounded = 0.0;
    double error   = 0.0;
};

/// s + e is exactly a + b for finite operands (Knuth's TwoSum).
ExactDouble twoSum(double a, double b) {
    const double s  = a + b;
    const double bb = s - a;
    const double e  = (a - (s - bb)) + (b - bb);
    return {s, e};
}

/// p + e is exactly a * b for finite operands when p is finite (the FMA gives the error).
ExactDouble twoProduct(double a, double b) {
    const double p = a * b;
    if (!std::isfinite(p)) {
        return {p, 0.0};
    }
    return {p, std::fma(a, b, -p)};
}

/// A lower bound on every double rounding of `value` reachable by a value within half an ulp of
/// the exact result.
double exactLower(const ExactDouble &value) {
    return value.error < 0.0
               ? std::nextafter(value.rounded, -std::numeric_limits<double>::infinity())
               : value.rounded;
}

double exactUpper(const ExactDouble &value) {
    return value.error > 0.0
               ? std::nextafter(value.rounded, std::numeric_limits<double>::infinity())
               : value.rounded;
}

Interval applyFloatTransfer(
    RangeTransfer transfer, IntervalDomain domain, const Interval &left, const Interval *right) {
    if (left.top || left.bottom || !std::isfinite(left.flo) || !std::isfinite(left.fhi) ||
        left.flo > left.fhi) {
        return Interval::all();
    }
    if (right != nullptr && (right->top || right->bottom || !std::isfinite(right->flo) ||
                             !std::isfinite(right->fhi) || right->flo > right->fhi)) {
        return Interval::all();
    }
    const auto narrowLower = [domain](double value) {
        return domain == IntervalDomain::Float32 ? downToFloat32(value) : value;
    };
    const auto narrowUpper = [domain](double value) {
        return domain == IntervalDomain::Float32 ? upToFloat32(value) : value;
    };
    switch (transfer) {
    case RangeTransfer::Add: {
        if (right == nullptr) {
            return Interval::all();
        }
        if (domain == IntervalDomain::Float32) {
            return floatRange(
                domain,
                narrowLower(left.flo + right->flo),
                narrowUpper(left.fhi + right->fhi));
        }
        const ExactDouble low  = twoSum(left.flo, right->flo);
        const ExactDouble high = twoSum(left.fhi, right->fhi);
        if (!std::isfinite(low.rounded) || !std::isfinite(high.rounded)) {
            return Interval::all();
        }
        return floatRange(domain, exactLower(low), exactUpper(high));
    }
    case RangeTransfer::Sub: {
        if (right == nullptr) {
            return Interval::all();
        }
        if (domain == IntervalDomain::Float32) {
            return floatRange(
                domain,
                narrowLower(left.flo - right->fhi),
                narrowUpper(left.fhi - right->flo));
        }
        const ExactDouble low  = twoSum(left.flo, -right->fhi);
        const ExactDouble high = twoSum(left.fhi, -right->flo);
        if (!std::isfinite(low.rounded) || !std::isfinite(high.rounded)) {
            return Interval::all();
        }
        return floatRange(domain, exactLower(low), exactUpper(high));
    }
    case RangeTransfer::Mul: {
        if (right == nullptr) {
            return Interval::all();
        }
        const double a[2] = {left.flo, left.fhi};
        const double b[2] = {right->flo, right->fhi};
        if (domain == IntervalDomain::Float32) {
            double lo = std::numeric_limits<double>::infinity();
            double hi = -std::numeric_limits<double>::infinity();
            for (const double x : a) {
                for (const double y : b) {
                    const double product = x * y;
                    if (!std::isfinite(product)) {
                        return Interval::all();
                    }
                    lo = std::min(lo, product);
                    hi = std::max(hi, product);
                }
            }
            return floatRange(domain, narrowLower(lo), narrowUpper(hi));
        }
        double lo = std::numeric_limits<double>::infinity();
        double hi = -std::numeric_limits<double>::infinity();
        for (const double x : a) {
            for (const double y : b) {
                const ExactDouble product = twoProduct(x, y);
                if (!std::isfinite(product.rounded)) {
                    return Interval::all();
                }
                lo = std::min(lo, exactLower(product));
                hi = std::max(hi, exactUpper(product));
            }
        }
        return floatRange(domain, lo, hi);
    }
    case RangeTransfer::Neg: {
        if (domain == IntervalDomain::Float32) {
            return floatRange(domain, narrowLower(-left.fhi), narrowUpper(-left.flo));
        }
        return floatRange(domain, -left.fhi, -left.flo);
    }
    case RangeTransfer::Abs: {
        double lo = 0.0;
        double hi = 0.0;
        if (left.flo >= 0.0) {
            lo = left.flo;
            hi = left.fhi;
        } else if (left.fhi <= 0.0) {
            lo = -left.fhi;
            hi = -left.flo;
        } else {
            lo = 0.0;
            hi = std::max(-left.flo, left.fhi);
        }
        return floatRange(domain, narrowLower(lo), narrowUpper(hi));
    }
    case RangeTransfer::Min: {
        if (right == nullptr) {
            return Interval::all();
        }
        return floatRange(
            domain,
            narrowLower(std::min(left.flo, right->flo)),
            narrowUpper(std::min(left.fhi, right->fhi)));
    }
    case RangeTransfer::Max: {
        if (right == nullptr) {
            return Interval::all();
        }
        return floatRange(
            domain,
            narrowLower(std::max(left.flo, right->flo)),
            narrowUpper(std::max(left.fhi, right->fhi)));
    }
    case RangeTransfer::Div:
    case RangeTransfer::Mod:
    case RangeTransfer::FloorDiv:
    case RangeTransfer::FloorMod:
    case RangeTransfer::BitAnd:
    case RangeTransfer::BitOr:
    case RangeTransfer::BitXor:
    case RangeTransfer::Shl:
    case RangeTransfer::Shr:
    case RangeTransfer::Cast:
    case RangeTransfer::None:
        break;
    }
    return Interval::all();
}

Interval transferRange(
    RangeTransfer transfer, IntervalDomain domain, const Interval &left, const Interval *right) {
    if (transfer == RangeTransfer::None) {
        return Interval::all();
    }
    if (left.domain != domain || (right != nullptr && right->domain != domain)) {
        return Interval::all();
    }
    switch (domain) {
    case IntervalDomain::Int32:
    case IntervalDomain::Int64:
        return applyIntTransfer(transfer, domain, left, right);
    case IntervalDomain::Float32:
    case IntervalDomain::Float64:
        return applyFloatTransfer(transfer, domain, left, right);
    }
    return Interval::all();
}

/// Converts an interval to the value domain of a scalar conversion node. The conversion kernels
/// round integer-to-float and truncate float-to-integer and fault when a value leaves the target;
/// a bound the target cannot hold, or one whose rounding is not exact here, answers the top.
Interval convertRange(IntervalDomain target, const Interval &source) {
    if (source.top || source.bottom) {
        return Interval::all();
    }
    const IntervalDomain from = source.domain;
    if (from == target) {
        switch (target) {
        case IntervalDomain::Int32:
        case IntervalDomain::Int64:
            return intRange(target, source.lo, source.hi);
        case IntervalDomain::Float32:
        case IntervalDomain::Float64:
            return floatRange(target, source.flo, source.fhi);
        }
        return Interval::all();
    }
    const bool fromInt = from == IntervalDomain::Int32 || from == IntervalDomain::Int64;
    const bool toInt   = target == IntervalDomain::Int32 || target == IntervalDomain::Int64;
    if (fromInt && toInt) {
        if (target == IntervalDomain::Int32) {
            if (source.lo < kInt32Min || source.hi > kInt32Max) {
                return Interval::all();
            }
            return intRange(target, source.lo, source.hi);
        }
        return intRange(target, source.lo, source.hi);
    }
    if (fromInt && !toInt) {
        if (target == IntervalDomain::Float64) {
            constexpr std::int64_t kExact = std::int64_t{1} << 53;
            if (source.lo < -kExact || source.hi > kExact) {
                return Interval::all();
            }
            return floatRange(
                target,
                static_cast<double>(source.lo),
                static_cast<double>(source.hi));
        }
        constexpr std::int64_t kExact = std::int64_t{1} << 24;
        if (source.lo < -kExact || source.hi > kExact) {
            return Interval::all();
        }
        return floatRange(target, static_cast<double>(source.lo), static_cast<double>(source.hi));
    }
    if (!fromInt && toInt) {
        if (!std::isfinite(source.flo) || !std::isfinite(source.fhi) || source.flo > source.fhi) {
            return Interval::all();
        }
        const double domainMin = target == IntervalDomain::Int32 ? static_cast<double>(kInt32Min)
                                                                 : static_cast<double>(kInt64Min);
        const double domainEnd = target == IntervalDomain::Int32
                                     ? static_cast<double>(kInt32Max) + 1.0
                                     : 9223372036854775808.0;
        if (source.flo < domainMin || source.fhi >= domainEnd) {
            return Interval::all();
        }
        const double low  = std::trunc(source.flo);
        const double high = std::trunc(source.fhi);
        return intRange(target, static_cast<std::int64_t>(low), static_cast<std::int64_t>(high));
    }
    // Float to float. f32 values are exact in double, and f64 to f32 is rounded outward.
    if (target == IntervalDomain::Float64) {
        return floatRange(target, source.flo, source.fhi);
    }
    return floatRange(target, downToFloat32(source.flo), upToFloat32(source.fhi));
}

/// The integer a node holds as a constant, when it is one. Used for a shift's `with` count, which
/// is a compile-time value of the call rather than an operand the range propagates through.
std::optional<std::int64_t> constantInteger(const graph::GraphView &view, graph::NodeRef ref) {
    const std::optional<::slot_t> constant = view.constantOf(ref);
    if (!constant) {
        return std::nullopt;
    }
    const camel::core::type::Type *type = view.typeOf(ref);
    if (type == nullptr) {
        return std::nullopt;
    }
    if (type->code() == TypeCode::Int32) {
        return camel::core::rtdata::fromSlot<std::int32_t>(*constant);
    }
    if (type->code() == TypeCode::Int64) {
        return camel::core::rtdata::fromSlot<std::int64_t>(*constant);
    }
    return std::nullopt;
}

/// The ordering a comparison states about one of its operands, turned into a bound on that
/// operand's interval. `stateOnLeft` says which operand the bound is for; `truth` says whether the
/// comparison holds. `None` or a non-integer domain leaves the range as it is.
Interval narrowByComparison(
    IntervalDomain domain, Interval current, const Interval &other, RangeComparison comparison,
    bool stateOnLeft, bool truth) {
    if (comparison == RangeComparison::None ||
        (domain != IntervalDomain::Int32 && domain != IntervalDomain::Int64)) {
        return current;
    }
    if (current.bottom || other.bottom || other.top) {
        return current;
    }
    if (current.top) {
        current.top    = false;
        current.domain = domain;
        current.lo     = domain == IntervalDomain::Int32 ? kInt32Min : kInt64Min;
        current.hi     = domain == IntervalDomain::Int32 ? kInt32Max : kInt64Max;
    }
    if (current.domain != domain || other.domain != domain) {
        return current;
    }
    RangeComparison relation = comparison;
    if (!stateOnLeft) {
        switch (relation) {
        case RangeComparison::Lt:
            relation = RangeComparison::Gt;
            break;
        case RangeComparison::Le:
            relation = RangeComparison::Ge;
            break;
        case RangeComparison::Gt:
            relation = RangeComparison::Lt;
            break;
        case RangeComparison::Ge:
            relation = RangeComparison::Le;
            break;
        default:
            return current;
        }
    }
    if (!truth) {
        switch (relation) {
        case RangeComparison::Lt:
            relation = RangeComparison::Ge;
            break;
        case RangeComparison::Le:
            relation = RangeComparison::Gt;
            break;
        case RangeComparison::Gt:
            relation = RangeComparison::Le;
            break;
        case RangeComparison::Ge:
            relation = RangeComparison::Lt;
            break;
        default:
            return current;
        }
    }
    std::int64_t lo = current.lo;
    std::int64_t hi = current.hi;
    switch (relation) {
    case RangeComparison::Lt:
        if (other.hi == kInt64Min) {
            return Interval::empty();
        }
        hi = std::min(hi, other.hi - 1);
        break;
    case RangeComparison::Le:
        hi = std::min(hi, other.hi);
        break;
    case RangeComparison::Gt:
        if (other.lo == kInt64Max) {
            return Interval::empty();
        }
        lo = std::max(lo, other.lo + 1);
        break;
    case RangeComparison::Ge:
        lo = std::max(lo, other.lo);
        break;
    default:
        return current;
    }
    if (lo > hi) {
        return Interval::empty();
    }
    return intRange(domain, lo, hi);
}

// ---- computing one node ------------------------------------------------------------------------

/// The domain of the single state a loop carries, when its node's own value is not that state.
///
/// A `while` loop delivers its states as a stream and a collecting loop can carry them in a
/// sequence beside the state; the range of the loop itself is the range of the states it hands on,
/// read from the type of the state's initial value. A loop with several states or a non-scalar
/// state has none, and keeps whatever its node type already decides.
std::optional<IntervalDomain> loopStateDomain(const graph::GraphView &view, graph::NodeRef ref) {
    const graph::LoopForm form = view.loopFormOf(ref);
    // The collection slots beside the states carry sequences for the loop's visible value; the
    // states themselves are still the normal inputs the loop carries, and the state port is read
    // the same way whether or not a slot sits beside it.
    const bool hasIterable                       = form.kind != camel::core::LoopKind::While;
    const std::span<const graph::NodeRef> inputs = view.inputs(ref, graph::PortGroup::Normal);
    if (inputs.size() != (hasIterable ? 2u : 1u)) {
        return std::nullopt;
    }
    return intervalDomainOf(view.typeOf(inputs[hasIterable ? 1u : 0u]));
}

/// The node whose range is the loop's next state. A collecting loop packs the next state beside the
/// sequence it appends in a fill of the tuple the loop hands on: the template is the first input
/// and the state is the first field. A loop with no collection result gives the next state
/// directly.
graph::NodeRef loopBodyState(
    const graph::GraphView &view, graph::NodeRef bodyResult, const graph::LoopForm &form) {
    if (form.collectionCount == 0) {
        return bodyResult;
    }
    if (bodyResult == graph::kNoNode ||
        view.shapeOf(bodyResult) != camel::ops::OperShape::Construction) {
        return graph::kNoNode;
    }
    const std::span<const graph::NodeRef> fields =
        view.inputs(bodyResult, graph::PortGroup::Normal);
    if (fields.size() < 2) {
        return graph::kNoNode;
    }
    return fields[1];
}

std::optional<Interval>
computeRange(std::span<const Anchor> anchors, const GraphAccess &graphs, ReadLog &log) {
    if (anchors.size() != 1 || anchors[0].graph == nullptr || anchors[0].node == kWholeGraph ||
        !graphs.view) {
        return std::nullopt;
    }
    const graph::Graph *graph    = anchors[0].graph;
    const graph::GraphView *view = graphs.view(*graph);
    if (view == nullptr) {
        return std::nullopt;
    }
    const graph::NodeRef ref = static_cast<graph::NodeRef>(anchors[0].node);
    if (!view->contains(ref)) {
        return std::nullopt;
    }
    const TypeCode code       = view->typeOf(ref) ? view->typeOf(ref)->code() : TypeCode::Other;
    const RangeType rangeType = rangeTypeOf(view->typeOf(ref));
    log.node(anchors[0].node);
    // A loop's own value is the state it hands on (a stream of the states for a `while`, or the
    // sequence the collecting form makes), so its range is the range of that state even where the
    // value's type is a stream or a sequence. The node keeps its one anchor; this reads the state
    // type from the initial value instead of from the delivered sequence.
    std::optional<IntervalDomain> domain =
        view->kindOf(ref) == graph::NodeKind::Loop ? loopStateDomain(*view, ref) : std::nullopt;
    if (!domain) {
        if (rangeType == RangeType::None) {
            return std::nullopt;
        }
        if (rangeType == RangeType::Numeric) {
            return Interval::all();
        }
        if (rangeType == RangeType::RangeValue) {
            domain = IntervalDomain::Int64;
        } else {
            domain = intervalDomainOf(view->typeOf(ref));
            if (!domain) {
                return Interval::all();
            }
        }
    }

    const auto readValue = [&](graph::NodeRef source, Interval &out) {
        // 1: a value; 0: the value is not known yet; -1: the value is the top or unusable.
        log.node(static_cast<NodeId>(source));
        std::shared_ptr<const void> raw;
        switch (programValueOf(rangeKind(), *graph, static_cast<NodeId>(source), raw)) {
        case ProgramValueState::Value:
            if (!raw) {
                return -1;
            }
            out = *static_cast<const Interval *>(raw.get());
            if (out.top || out.bottom) {
                return -1;
            }
            return 1;
        case ProgramValueState::Unknown:
            return 0;
        default:
            return -1;
        }
    };

    // A branch value joins its arms; when the selector is an ordering comparison between an arm's
    // value and another operand, the arm is read under the condition that selects it. The arm's
    // own node keeps its range -- only the contribution the branch hands on is narrowed.
    const auto computeBranch = [&]() -> std::optional<Interval> {
        const graph::NodeRef pick = view->branchOf(ref);
        if (pick == graph::kNoNode) {
            return Interval::all();
        }
        const std::span<const graph::NodeRef> arms = view->armResultsOf(ref);
        if (arms.empty()) {
            return Interval::all();
        }
        RangeComparison comparison = RangeComparison::None;
        std::span<const graph::NodeRef> conditionOperands;
        if (arms.size() == 2) {
            const std::span<const graph::NodeRef> normal =
                view->inputs(pick, graph::PortGroup::Normal);
            if (!normal.empty() && view->kindOf(normal[0]) == graph::NodeKind::Oper) {
                const camel::core::OperId oper = view->operatorOf(normal[0]);
                if (oper != camel::core::kNoOper) {
                    if (const auto *semantics =
                            camel::core::OperatorTable::instance().semantics(oper);
                        semantics != nullptr) {
                        comparison = semantics->comparison;
                    }
                }
                conditionOperands = view->inputs(normal[0], graph::PortGroup::Normal);
            }
        }
        Interval joined;
        bool has = false;
        for (std::size_t index = 0; index < arms.size(); ++index) {
            Interval arm;
            int state = readValue(arms[index], arm);
            if (state == 0) {
                log.defer();
                return std::nullopt;
            }
            if (state < 0) {
                arm = Interval::all();
            }
            if (comparison != RangeComparison::None && conditionOperands.size() == 2) {
                const bool leftIsArm  = conditionOperands[0] == arms[index];
                const bool rightIsArm = conditionOperands[1] == arms[index];
                if (leftIsArm != rightIsArm) {
                    Interval other;
                    const int otherState =
                        readValue(leftIsArm ? conditionOperands[1] : conditionOperands[0], other);
                    if (otherState == 0) {
                        log.defer();
                        return std::nullopt;
                    }
                    if (otherState > 0) {
                        arm = narrowByComparison(
                            *domain,
                            arm,
                            other,
                            comparison,
                            leftIsArm,
                            index == 0);
                    }
                }
            }
            if (arm.bottom) {
                continue;
            }
            if (!has) {
                joined = arm;
                has    = true;
            } else if (const std::optional<Interval> hull = joinRanges(joined, arm)) {
                joined = *hull;
            } else {
                return Interval::all();
            }
        }
        return has ? std::optional<Interval>(joined) : std::optional<Interval>(Interval::all());
    };

    if (view->branchOf(ref) != graph::kNoNode) {
        const std::optional<Interval> branch = computeBranch();
        if (branch) {
            return *branch;
        }
        return std::nullopt;
    }

    switch (view->kindOf(ref)) {
    case graph::NodeKind::Data: {
        const std::optional<::slot_t> constant = view->constantOf(ref);
        if (!constant) {
            return Interval::all();
        }
        if (rangeType == RangeType::RangeValue) {
            return rangeConstantElements(*constant);
        }
        switch (code) {
        case TypeCode::Int32:
            return pointInt(*domain, camel::core::rtdata::fromSlot<std::int32_t>(*constant));
        case TypeCode::Int64:
            return pointInt(*domain, camel::core::rtdata::fromSlot<std::int64_t>(*constant));
        case TypeCode::Float32: {
            const float value = camel::core::rtdata::fromSlot<float>(*constant);
            if (!std::isfinite(value)) {
                return Interval::all();
            }
            return pointFloat(*domain, static_cast<double>(value));
        }
        case TypeCode::Float64: {
            const double value = camel::core::rtdata::fromSlot<double>(*constant);
            if (!std::isfinite(value)) {
                return Interval::all();
            }
            return pointFloat(*domain, value);
        }
        default:
            return Interval::all();
        }
    }
    case graph::NodeKind::Oper: {
        const camel::core::OperId oper = view->operatorOf(ref);
        if (oper == camel::core::kNoOper) {
            return Interval::all();
        }
        log.record(oper);
        const std::span<const graph::NodeRef> operands =
            view->inputs(ref, graph::PortGroup::Normal);
        // The last element of a sequence is one of the values the sequence's range describes.
        // A collecting loop hands its sequence out through a member read of the loop's
        // collection slot; that read has no range of its own, because only the LOOP anchors the
        // state range the sequence was collected from. Resolve that one structural read to the
        // loop for this reader, without giving the member read a fact of its own. A stream or
        // an ordinary array has no element range here: an array literal or an append keeps none,
        // and the stream path through EACH[collect] is not read by this batch, so both stay at
        // the top.
        if (view->shapeOf(ref) == camel::ops::OperShape::LastElement) {
            if (operands.size() != 1) {
                return Interval::all();
            }
            graph::NodeRef sequence = operands[0];
            log.node(static_cast<NodeId>(sequence));
            if (view->kindOf(sequence) == graph::NodeKind::Oper &&
                view->shapeOf(sequence) == camel::ops::OperShape::Access) {
                const std::span<const graph::NodeRef> base =
                    view->inputs(sequence, graph::PortGroup::Normal);
                if (base.size() == 1 && view->kindOf(base[0]) == graph::NodeKind::Loop &&
                    view->loopFormOf(base[0]).kind != LoopKind::While) {
                    sequence = base[0];
                    log.node(static_cast<NodeId>(sequence));
                }
            }
            Interval last;
            const int state = readValue(sequence, last);
            if (state == 0) {
                log.defer();
                return std::nullopt;
            }
            if (state < 0) {
                return Interval::all();
            }
            return last;
        }
        const camel::core::sem::OperatorSemantics *semantics =
            camel::core::OperatorTable::instance().semantics(oper);
        if (semantics == nullptr) {
            return Interval::all();
        }
        // A `Range` value is a record of elements; its fact is the integer domain those elements
        // occupy. The operator that builds the record declares its operands as the two ends and
        // the step, so the domain is read off those facts and not off the operator's name.
        if (rangeType == RangeType::RangeValue) {
            if (semantics->rangeElements != camel::core::sem::RangeElements::FromBounds ||
                operands.size() != 3) {
                return Interval::all();
            }
            Interval bounds[3];
            for (std::size_t index = 0; index < 3; ++index) {
                const int state = readValue(operands[index], bounds[index]);
                if (state == 0) {
                    log.defer();
                    return std::nullopt;
                }
                if (state < 0) {
                    return Interval::all();
                }
            }
            return closedRangeElements(bounds[0], bounds[1], bounds[2]);
        }
        const RangeTransfer transfer = semantics->range;
        const bool unary  = transfer == RangeTransfer::Neg || transfer == RangeTransfer::Abs ||
                            transfer == RangeTransfer::Shl || transfer == RangeTransfer::Shr ||
                            transfer == RangeTransfer::Cast;
        const bool binary = transfer == RangeTransfer::Add || transfer == RangeTransfer::Sub ||
                            transfer == RangeTransfer::Mul || transfer == RangeTransfer::Min ||
                            transfer == RangeTransfer::Max || transfer == RangeTransfer::Div ||
                            transfer == RangeTransfer::Mod || transfer == RangeTransfer::FloorDiv ||
                            transfer == RangeTransfer::FloorMod ||
                            transfer == RangeTransfer::BitAnd || transfer == RangeTransfer::BitOr ||
                            transfer == RangeTransfer::BitXor;
        if ((!unary && !binary && transfer != RangeTransfer::None) ||
            operands.size() != (unary ? 1u : 2u)) {
            return Interval::all();
        }
        if (transfer == RangeTransfer::None) {
            return Interval::all();
        }
        Interval left;
        if (const int state = readValue(operands[0], left); state == 0) {
            log.defer();
            return std::nullopt;
        } else if (state < 0) {
            return Interval::all();
        }
        if (transfer == RangeTransfer::Cast) {
            return convertRange(*domain, left);
        }
        if (transfer == RangeTransfer::Shl || transfer == RangeTransfer::Shr) {
            const std::span<const graph::NodeRef> with =
                view->inputs(ref, graph::PortGroup::Context);
            if (with.size() != 1) {
                return Interval::all();
            }
            const std::optional<std::int64_t> count = constantInteger(*view, with[0]);
            if (!count) {
                return Interval::all();
            }
            return applyShift(*domain, left, *count, transfer == RangeTransfer::Shl);
        }
        Interval right;
        if (binary) {
            if (const int state = readValue(operands[1], right); state == 0) {
                log.defer();
                return std::nullopt;
            } else if (state < 0) {
                return Interval::all();
            }
        }
        return transferRange(transfer, *domain, left, binary ? &right : nullptr);
    }
    case graph::NodeKind::Loop: {
        const graph::LoopForm form = view->loopFormOf(ref);
        const bool hasIterable                       = form.kind != LoopKind::While;
        const std::span<const graph::NodeRef> inputs = view->inputs(ref, graph::PortGroup::Normal);
        if (inputs.size() != (hasIterable ? 2u : 1u)) {
            return Interval::all();
        }
        const std::size_t stateIndex = hasIterable ? 1u : 0u;
        graph::NodeRef bodyResult = graph::kNoNode;
        for (const graph::RegionId region : view->regionsOwnedBy(ref)) {
            const graph::RegionRecord record = view->region(region);
            if (record.kind == graph::RegionKind::LoopBody) {
                bodyResult = record.result;
                break;
            }
        }
        if (bodyResult == graph::kNoNode || !view->contains(bodyResult)) {
            return Interval::all();
        }
        const graph::NodeRef stateResult = loopBodyState(*view, bodyResult, form);
        if (stateResult == graph::kNoNode || !view->contains(stateResult)) {
            return Interval::all();
        }
        Interval initial;
        if (const int state = readValue(inputs[stateIndex], initial); state == 0) {
            log.defer();
            return std::nullopt;
        } else if (state < 0) {
            return Interval::all();
        }
        Interval body;
        if (const int state = readValue(stateResult, body); state == 0) {
            log.defer();
            return std::nullopt;
        } else if (state < 0) {
            return Interval::all();
        }
        return joinRanges(initial, body);
    }
    case graph::NodeKind::Port: {
        const graph::RegionId regionId = view->regionOf(ref);
        if (regionId == graph::kNoRegion) {
            return Interval::all();
        }
        const graph::RegionRecord region = view->region(regionId);
        if ((region.kind != graph::RegionKind::LoopBody &&
             region.kind != graph::RegionKind::LoopCond) ||
            region.owner == graph::kNoNode || !view->contains(region.owner)) {
            return Interval::all();
        }
        const graph::LoopForm form = view->loopFormOf(region.owner);
        if (region.kind == graph::RegionKind::LoopCond && form.kind == LoopKind::For) {
            return Interval::all();
        }
        const bool hasIterable = form.kind != LoopKind::While;
        const std::span<const graph::NodeRef> loopInputs =
            view->inputs(region.owner, graph::PortGroup::Normal);
        const std::span<const graph::NodeRef> parameters = view->regionParameters(regionId);
        // The element of a counted interval loop is `from + round` over `0 <= round < to - from`,
        // so it spans `[from, to)`. The value is read from the pair of bounds the LOOP keeps in
        // its first input, not from the range value the head was written as: the head of this
        // form holds no range node, only the two ends. The round port of a loop over a range
        // value is this same counted interval `(0, count)`, so its range is `[0, count)`.
        if (region.kind == graph::RegionKind::LoopBody && hasIterable &&
            form.iterableForm == camel::core::LoopIterableForm::Interval && !parameters.empty() &&
            parameters[0] == ref) {
            if (loopInputs.empty()) {
                return Interval::all();
            }
            const std::span<const graph::NodeRef> bounds =
                view->inputs(loopInputs[0], graph::PortGroup::Normal);
            // The pair is built by a record construction, whose first input is the tuple
            // layout and whose next two inputs are the ends.
            if (view->shapeOf(loopInputs[0]) != camel::ops::OperShape::Construction ||
                bounds.size() < 3) {
                return Interval::all();
            }
            Interval from;
            Interval to;
            for (std::size_t index = 0; index < 2; ++index) {
                const int state = readValue(bounds[index + 1], index == 0 ? from : to);
                if (state == 0) {
                    log.defer();
                    return std::nullopt;
                }
                if (state < 0) {
                    return Interval::all();
                }
            }
            return intervalLoopElements(from, to);
        }
        if (loopInputs.size() != (hasIterable ? 2u : 1u)) {
            return Interval::all();
        }
        const std::size_t stateIndex = hasIterable ? 1u : 0u;
        const std::size_t statePortIndex =
            region.kind == graph::RegionKind::LoopBody && hasIterable ? 1u : 0u;
        if (parameters.size() != statePortIndex + 1 || parameters[statePortIndex] != ref) {
            // An element port of a `for` body carries an element of the sequence, not the state.
            return Interval::all();
        }
        // The state of a loop's body and condition is the loop's state. If the loop's own range is
        // known, use it; before it is, use the initial state as the temporary seed so the body can
        // compute the next value. Once the loop value exists, the port tracks it.
        log.node(static_cast<NodeId>(region.owner));
        Interval current;
        std::shared_ptr<const void> raw;
        switch (programValueOf(rangeKind(), *graph, static_cast<NodeId>(region.owner), raw)) {
        case ProgramValueState::Value:
            if (!raw) {
                return Interval::all();
            }
            current = *static_cast<const Interval *>(raw.get());
            break;
        case ProgramValueState::Unknown: {
            log.node(static_cast<NodeId>(loopInputs[stateIndex]));
            std::shared_ptr<const void> initialRaw;
            switch (programValueOf(
                rangeKind(),
                *graph,
                static_cast<NodeId>(loopInputs[stateIndex]),
                initialRaw)) {
            case ProgramValueState::Value:
                if (!initialRaw) {
                    return Interval::all();
                }
                current = *static_cast<const Interval *>(initialRaw.get());
                break;
            case ProgramValueState::Unknown:
                log.defer();
                return std::nullopt;
            default:
                return Interval::all();
            }
            break;
        }
        default:
            return Interval::all();
        }
        if (region.kind != graph::RegionKind::LoopBody || form.kind == LoopKind::For) {
            return current;
        }
        // The body runs only when the loop's condition holds: read the condition's comparison and
        // narrow the state by the bound it puts on this operand. The condition's own state port
        // keeps the un-narrowed range, because it is evaluated on states that may fail it.
        graph::NodeRef condition       = graph::kNoNode;
        graph::NodeRef conditionRegion = graph::kNoRegion;
        for (const graph::RegionId owned : view->regionsOwnedBy(region.owner)) {
            const graph::RegionRecord record = view->region(owned);
            if (record.kind == graph::RegionKind::LoopCond) {
                condition       = record.result;
                conditionRegion = owned;
                break;
            }
        }
        if (condition == graph::kNoNode || !view->contains(condition) ||
            view->kindOf(condition) != graph::NodeKind::Oper) {
            return current;
        }
        const camel::core::OperId oper = view->operatorOf(condition);
        if (oper == camel::core::kNoOper) {
            return current;
        }
        const camel::core::sem::OperatorSemantics *semantics =
            camel::core::OperatorTable::instance().semantics(oper);
        if (semantics == nullptr || semantics->comparison == RangeComparison::None) {
            return current;
        }
        const std::span<const graph::NodeRef> conditionOperands =
            view->inputs(condition, graph::PortGroup::Normal);
        if (conditionOperands.size() != 2) {
            return current;
        }
        const std::span<const graph::NodeRef> conditionParameters =
            view->regionParameters(conditionRegion);
        if (conditionParameters.empty()) {
            return current;
        }
        const graph::NodeRef conditionState = conditionParameters[0];
        bool stateOnLeft                    = false;
        graph::NodeRef otherNode            = graph::kNoNode;
        if (conditionOperands[0] == conditionState) {
            stateOnLeft = true;
            otherNode   = conditionOperands[1];
        } else if (conditionOperands[1] == conditionState) {
            stateOnLeft = false;
            otherNode   = conditionOperands[0];
        } else {
            return current;
        }
        Interval other;
        const int otherState = readValue(otherNode, other);
        if (otherState == 0) {
            log.defer();
            return std::nullopt;
        }
        if (otherState < 0) {
            return current;
        }
        return narrowByComparison(
            *domain,
            current,
            other,
            semantics->comparison,
            stateOnLeft,
            true);
    }
    default:
        return Interval::all();
    }
}

} // namespace

// ---- the kind ----------------------------------------------------------------------------------

CAMEL_FACT_KIND(
    camel::facts, rangeKind,
    ::camel::facts::registerKind<Interval>(::camel::facts::Kind<Interval>{
        .key     = "core.range",
        .owner   = "core",
        .version = 1,
        // Derived: the range is a function of the node, its operands and the operator declarations,
        // all of which the graph and the operator table state.
        .cls = Class::Derived,
        // One node: a range is asked of the value one node produces.
        .scope = Scope::Node,
        // A parameter and a call result are the join of the actuals and the callee exits the call
        // structure and the functions it reaches decide; every other node answers from its own
        // operands. The computation reports the nodes and operator records it read, and the program
        // scope stamps the call structure beside them.
        .dependence = Dependence::CallStructure,
        // Adding nodes or edges cannot widen the range a node's operands and operator give it.
        .monotone = false,
        .compute  = computeRange,
        // Alternatives join by the hull; equivalent writings meet by the intersection, which is the
        // empty set when they do not overlap; an unknown value is the top.
        .join   = joinRanges,
        .meet   = meetRanges,
        .widen  = widenRanges,
        .narrow = narrowRanges,
        .top    = [] { return std::optional<Interval>(Interval::all()); },
        .print  = printRange,
        // Default anchorsIn: every node of the view. A node whose type is not a scalar number
        // computes no fact; its absence is the top, and the shared solver drops an absent value.
        .anchorsIn = {},
    }));

std::optional<Interval> rangeOf(Store &store, const graph::Graph &graph, NodeId node) {
    const Anchor anchor{&graph, node};
    const std::shared_ptr<const Interval> value =
        store.obtain<Interval>(rangeKind(), std::span<const Anchor>(&anchor, 1));
    if (!value) {
        return std::nullopt;
    }
    return *value;
}

} // namespace camel::facts