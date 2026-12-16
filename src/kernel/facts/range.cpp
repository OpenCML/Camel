// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `core.range`: how an interval is computed, joined, met and widened, and how a node's value
 * transfers through the operators whose range transfer the operator table declares.
 *
 * The registration is an ordinary value kind: the shared solver in `program.cpp` runs the fixed
 * point across parameters, calls and pass-through nodes. This file computes a node's own value
 * from its operands (or from a while loop's initial state and body), states the lattice laws, and
 * widens a range that keeps moving. Nothing else has a cache or a solver of its own.
 */

#include "camel/facts/range.h"

#include "camel/core/loop_kind.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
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
using camel::core::sem::RangeTransfer;
using camel::core::type::TypeCode;

constexpr std::int64_t kInt32Min = std::numeric_limits<std::int32_t>::min();
constexpr std::int64_t kInt32Max = std::numeric_limits<std::int32_t>::max();
constexpr std::int64_t kInt64Min = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t kInt64Max = std::numeric_limits<std::int64_t>::max();

// ---- the lattice -------------------------------------------------------------------------------

/// A scalar number the interval domain covers, a numeric value it does not (f16, bf16, a complex
/// number, a numeric aggregate), or a node with no range fact at all.
enum class RangeType { None, Scalar, Numeric };

RangeType rangeTypeOf(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return RangeType::None;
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
        if (candidate.lo < previous.lo || candidate.hi > previous.hi) {
            return Interval::all();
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

// ---- computing one node ------------------------------------------------------------------------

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
    if (rangeType == RangeType::None) {
        return std::nullopt;
    }
    if (rangeType == RangeType::Numeric) {
        return Interval::all();
    }
    const std::optional<IntervalDomain> domain = intervalDomainOf(view->typeOf(ref));
    if (!domain) {
        return Interval::all();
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

    switch (view->kindOf(ref)) {
    case graph::NodeKind::Data: {
        const std::optional<::slot_t> constant = view->constantOf(ref);
        if (!constant) {
            return Interval::all();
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
        const camel::core::sem::OperatorSemantics *semantics =
            camel::core::OperatorTable::instance().semantics(oper);
        if (semantics == nullptr) {
            return Interval::all();
        }
        const RangeTransfer transfer = semantics->range;
        const std::span<const graph::NodeRef> operands =
            view->inputs(ref, graph::PortGroup::Normal);
        const bool unary  = transfer == RangeTransfer::Neg || transfer == RangeTransfer::Abs;
        const bool binary = transfer == RangeTransfer::Add || transfer == RangeTransfer::Sub ||
                            transfer == RangeTransfer::Mul;
        if ((!unary && !binary) || operands.size() != (unary ? 1u : 2u)) {
            return Interval::all();
        }
        Interval left;
        if (const int state = readValue(operands[0], left); state == 0) {
            log.defer();
            return std::nullopt;
        } else if (state < 0) {
            return Interval::all();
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
        if (form.kind != LoopKind::While || form.collectionCount != 0) {
            return Interval::all();
        }
        const std::span<const graph::NodeRef> inputs = view->inputs(ref, graph::PortGroup::Normal);
        if (inputs.size() != 1) {
            return Interval::all();
        }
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
        Interval initial;
        if (const int state = readValue(inputs[0], initial); state == 0) {
            log.defer();
            return std::nullopt;
        } else if (state < 0) {
            return Interval::all();
        }
        Interval body;
        if (const int state = readValue(bodyResult, body); state == 0) {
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
        if (form.kind != LoopKind::While || form.collectionCount != 0) {
            return Interval::all();
        }
        const std::span<const graph::NodeRef> loopInputs =
            view->inputs(region.owner, graph::PortGroup::Normal);
        if (loopInputs.size() != 1) {
            return Interval::all();
        }
        // The state of a while loop's body and condition is the loop's state. If the loop's own
        // range is known, use it; before it is, use the initial state as the temporary seed so the
        // body can compute the next value. Once the loop value exists, the port tracks it.
        log.node(static_cast<NodeId>(region.owner));
        std::shared_ptr<const void> raw;
        switch (programValueOf(rangeKind(), *graph, static_cast<NodeId>(region.owner), raw)) {
        case ProgramValueState::Value:
            if (!raw) {
                return Interval::all();
            }
            return *static_cast<const Interval *>(raw.get());
        case ProgramValueState::Unknown: {
            log.node(static_cast<NodeId>(loopInputs[0]));
            std::shared_ptr<const void> initialRaw;
            switch (programValueOf(
                rangeKind(),
                *graph,
                static_cast<NodeId>(loopInputs[0]),
                initialRaw)) {
            case ProgramValueState::Value:
                if (!initialRaw) {
                    return Interval::all();
                }
                return *static_cast<const Interval *>(initialRaw.get());
            case ProgramValueState::Unknown:
                log.defer();
                return std::nullopt;
            default:
                return Interval::all();
            }
        }
        default:
            return Interval::all();
        }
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
        .join  = joinRanges,
        .meet  = meetRanges,
        .widen = widenRanges,
        .top   = [] { return std::optional<Interval>(Interval::all()); },
        .print = printRange,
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