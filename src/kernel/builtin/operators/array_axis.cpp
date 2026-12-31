// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The layout atoms and the reductions along an axis of the `array` module (stdlib/array.cml):
 * `shape`, `numel`, `dim`, `elements` and `to_bytes`, and `sum_axis`, `mean_axis`, `min_axis`,
 * `max_axis`, `argmax_axis` and `argmin_axis`, each the one native operator under the Camel
 * function that has its name. They are generic declarations (`::<T>`), so there is one executor
 * for each and it reads the element type of the array it is given.
 *
 * An array is a tensor here: a contiguous block in row-major order, its extents beside it. A
 * reduction along axis `a` views it as [outer, extent(a), inner] and reduces the middle
 * dimension; the result has the extents with `a` removed, or kept as 1 with `keepdims`.
 *
 * What each computes is what stdlib/array.cml says of the function:
 *
 *   - a float element type (f32, f64, bf16, f16) is summed in f64 from +0 in ascending order and
 *     rounded once into the element type (design principles 8.3); an integer element type is
 *     summed in itself and wraps around on overflow, as `+` does;
 *   - `mean` is the f64 sum divided by the extent in f64, rounded once, for a float element type;
 *   - `min` and `max` are IEEE 754-2019 minimum and maximum (camel/core/math/minmax.h, the one
 *     statement of the comparison): a NaN gives NaN, -0 is below +0;
 *   - `argmax` and `argmin` give the position of the winner: the first NaN if there is one, +0
 *     above -0, the earlier position on a tie (design principles 8.7);
 *   - the extent of an axis that is empty sums to 0; `mean`, `min`, `max`, `argmax` and `argmin`
 *     of it are faults, as is an axis outside the rank (kind `InvalidArgument`).
 */

#include "array.h"

#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/core/math/mean.h"
#include "camel/core/math/minmax.h"
#include "camel/core/operator.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/axis.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/type.h"
#include "camel/core/type/composite/array.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <source_location>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace mm = camel::core::mm;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;

namespace {

[[noreturn]] void refuse(const char *where, const std::string &message) {
    throwRuntimeFault(RuntimeDiag::InvalidArgument, where, message);
}

/// A shape as the errors of `stack` name a row: `[2, 3]`.
std::string shapeText(std::span<const int64_t> shape) {
    std::string text = "[";
    for (size_t i = 0; i < shape.size(); ++i) {
        if (i != 0) {
            text += ", ";
        }
        text += std::to_string(shape[i]);
    }
    text += "]";
    return text;
}

/// An array viewed as [outer, extent, inner] around one axis.
struct AxisSplit {
    int64_t outer  = 1;
    int64_t extent = 1;
    int64_t inner  = 1;
};

AxisSplit splitAt(const Array *array, size_t axis) {
    AxisSplit split;
    const auto shape = array->shapeSpan();
    for (size_t i = 0; i < axis; ++i) {
        split.outer *= shape[i];
    }
    split.extent = shape[axis];
    for (size_t i = axis + 1; i < shape.size(); ++i) {
        split.inner *= shape[i];
    }
    return split;
}

std::vector<int64_t> reducedShape(const Array *array, size_t axis, bool keepdims) {
    std::vector<int64_t> shape = array->shapeVector();
    if (keepdims) {
        shape[axis] = 1;
    } else {
        shape.erase(shape.begin() + static_cast<std::ptrdiff_t>(axis));
    }
    return shape;
}

Array *newArray(TypeCode code, const std::vector<int64_t> &shape) {
    return Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        ArrayType::create(Type::create(code)),
        shape,
        false);
}

/// The element as a double, exactly (a bf16 or an f16 widens to f32 first, which is exact).
template <typename T> double widened(T value) {
    if constexpr (is_reduced_float_v<T>) {
        return static_cast<double>(value.toFloat());
    } else {
        return static_cast<double>(value);
    }
}

template <typename T> inline constexpr bool isFloatElement = is_ieee_float_v<T>;

/// Calls `fn` with a value of the element type of `array`, whichever of the six numeric element
/// types it holds; any other element type is refused.
template <typename Fn> slot_t dispatchNumeric(const Array *array, const char *where, Fn &&fn) {
    switch (array->dtype()) {
    case TypeCode::Int32:
        return fn(Int32{});
    case TypeCode::Int64:
        return fn(Int64{});
    case TypeCode::Float32:
        return fn(Float32{});
    case TypeCode::Float64:
        return fn(Float64{});
    case TypeCode::BFloat16:
        return fn(BFloat16{});
    case TypeCode::Float16:
        return fn(Float16{});
    default:
        refuse(where, "the elements are neither integers nor floating-point numbers");
    }
}

enum class Reduce { Sum, Mean, Min, Max, ArgMax, ArgMin };

constexpr const char *nameOf(Reduce op) {
    switch (op) {
    case Reduce::Sum:
        return "array.sum_axis";
    case Reduce::Mean:
        return "array.mean_axis";
    case Reduce::Min:
        return "array.min_axis";
    case Reduce::Max:
        return "array.max_axis";
    case Reduce::ArgMax:
        return "array.argmax_axis";
    default:
        return "array.argmin_axis";
    }
}

/// Whether element `x` is strictly better than the current best `best` for a position search:
/// the first NaN wins and then stays, a larger (smaller) value wins, and between two zeros +0 is
/// above -0.
template <typename T> bool betterPosition(T x, T best, bool largest) {
    if constexpr (isFloatElement<T>) {
        const double a = widened(x);
        const double b = widened(best);
        if (b != b) {
            return false; // the first NaN is kept
        }
        if (a != a) {
            return true;
        }
        if (a == b) {
            if (a != 0.0 || std::signbit(a) == std::signbit(b)) {
                return false;
            }
            return largest ? !std::signbit(a) : std::signbit(a);
        }
        return largest ? a > b : a < b;
    } else {
        return largest ? x > best : x < best;
    }
}

template <typename T> slot_t reduceAxis(Reduce op, ArgsView &norm, bool keepdims, size_t axis) {
    const bool position   = op == Reduce::ArgMax || op == Reduce::ArgMin;
    const Array *input    = norm.arrayValue(0);
    const AxisSplit split = splitAt(input, axis);
    if (split.extent == 0 &&
        (op == Reduce::Min || op == Reduce::Max || op == Reduce::ArgMax || op == Reduce::ArgMin)) {
        refuse(nameOf(op), std::format("the axis {} has no element", axis));
    }
    const std::vector<int64_t> shape = reducedShape(input, axis, keepdims);
    Array *out                       = newArray(position ? TypeCode::Int64 : input->dtype(), shape);
    // The input is read again after the allocation, which may have moved it.
    input            = norm.hostArray(0);
    const T *src     = input->dataAs<T>();
    const int64_t in = split.inner;
    for (int64_t o = 0; o < split.outer; ++o) {
        for (int64_t i = 0; i < in; ++i) {
            const int64_t base = o * split.extent * in + i;
            const int64_t lane = o * in + i;
            auto at            = [&](int64_t k) -> T { return src[base + k * in]; };
            switch (op) {
            case Reduce::Sum: {
                if constexpr (isFloatElement<T>) {
                    double acc = 0.0;
                    for (int64_t k = 0; k < split.extent; ++k) {
                        acc += widened(at(k));
                    }
                    out->dataAs<T>()[lane] = T(acc);
                } else {
                    using U = std::make_unsigned_t<T>;
                    U acc{};
                    for (int64_t k = 0; k < split.extent; ++k) {
                        acc = static_cast<U>(acc + static_cast<U>(at(k)));
                    }
                    out->dataAs<T>()[lane] = static_cast<T>(acc);
                }
            } break;
            case Reduce::Mean: {
                // The normative form (design principles; camel/core/math/mean.h): the lane's sum is
                // the same accumulation `sum` uses -- f64 from +0 for a float element type, the
                // exact integer accumulator for an integer one -- divided by the extent in f64, and
                // the quotient converted into the element type once. An integer lane answers
                // `int(sum / numel)`: `[1, 2, 4]` gives `2`. A lane with no element divides 0.0 by
                // 0.0, which is the canonical NaN.
                if constexpr (isFloatElement<T>) {
                    double acc = 0.0;
                    for (int64_t k = 0; k < split.extent; ++k) {
                        acc += widened(at(k));
                    }
                    out->dataAs<T>()[lane] = camel::core::math::meanValue<T>(acc, split.extent);
                } else {
                    using U = std::make_unsigned_t<T>;
                    U acc{};
                    for (int64_t k = 0; k < split.extent; ++k) {
                        acc = static_cast<U>(acc + static_cast<U>(at(k)));
                    }
                    out->dataAs<T>()[lane] = camel::core::math::meanValue<T>(
                        static_cast<double>(static_cast<int64_t>(acc)),
                        split.extent);
                }
            } break;
            case Reduce::Min:
            case Reduce::Max: {
                T best = at(0);
                for (int64_t k = 1; k < split.extent; ++k) {
                    if constexpr (isFloatElement<T>) {
                        best = op == Reduce::Min ? camel::core::math::minOf(best, at(k))
                                                 : camel::core::math::maxOf(best, at(k));
                    } else {
                        best = op == Reduce::Min ? std::min(best, at(k)) : std::max(best, at(k));
                    }
                }
                out->dataAs<T>()[lane] = best;
            } break;
            default: {
                int64_t best = 0;
                for (int64_t k = 1; k < split.extent; ++k) {
                    if (betterPosition(at(k), at(best), op == Reduce::ArgMax)) {
                        best = k;
                    }
                }
                out->dataAs<Int64>()[lane] = best;
            } break;
            }
        }
    }
    return toSlot(out);
}

template <Reduce op> slot_t axisKernel(ArgsView &, ArgsView &norm, Context &) {
    const Array *input = norm.arrayValue(0);
    const size_t axis  = camel::core::rtdata::requireAxis(
        norm.get<Int64>(1),
        input->rank(),
        [&](const std::string &why) { refuse(nameOf(op), why); },
        camel::core::rtdata::axisInputShape(input->shapeSpan()));
    const bool keep = norm.get<Bool>(2);
    return dispatchNumeric(input, nameOf(op), [&](auto tag) {
        return reduceAxis<decltype(tag)>(op, norm, keep, axis);
    });
}

} // namespace

// ---- layout ----

/// `array:shape`: the extents of the array, in order.
slot_t __array_shape__(ArgsView &, ArgsView &norm, Context &) {
    const Array *input = norm.arrayValue(0);
    const size_t rank  = input->rank();
    std::vector<Int64> extents(input->shape(), input->shape() + rank);
    Array *out = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        ArrayType::create(Type::Int64()),
        rank);
    for (size_t i = 0; i < rank; ++i) {
        out->set<Int64>(i, extents[i]);
    }
    return toSlot(out);
}

/// `array:numel`: the number of elements, the product of the extents.
slot_t __array_numel__(ArgsView &, ArgsView &norm, Context &) {
    return toSlot(static_cast<Int64>(norm.arrayValue(0)->numel()));
}

/// `array:elements`: the elements in row-major order as an array of one dimension. A contiguous
/// array shares its data block; a one-dimensional or non-compact one is the answer itself, and the
/// answer takes a reference of its own because an operator result is owned.
slot_t __array_elements__(ArgsView &, ArgsView &norm, Context &) {
    Array *input = norm.arrayValue(0);
    if (input->rank() <= 1 || !input->isCompact()) {
        const slot_t answer = toSlot(input);
        retainReturnedValue(answer);
        return answer;
    }
    const std::array<int64_t, 1> extents{static_cast<int64_t>(input->numel())};
    return toSlot(Array::view(input, extents, 0));
}

/// `array:stack`: the rows of a rank-one array as the one array whose first dimension is the
/// rows. The row type is the element type of the rows type: a row is an array for an array
/// element type and a value otherwise.
///
/// A scalar row is already the array the stack answers -- the elements of `rows` are the array's
/// elements -- so the operand is handed back with a reference of its own. An array row is one
/// element of a slots array: the rows' shapes must agree, each row's elements are the answer's in
/// order, and a row that differs is a fault naming it and the first row. Each element enters the
/// answer by the storage its type has: a reference element takes one more count, and a pure-data
/// element is copied as its bytes. When the rows type states no row, the rows type says what the
/// answer's shape is: one zero for the rows and the extents it states, with a zero for an extent
/// it leaves unknown (`stack` of a `T[][0]` has shape `[0, 0]`).
slot_t __array_stack__(ArgsView &, ArgsView &norm, Context &) {
    const auto *rowsType   = asArrayType(norm.type(0));
    const auto *resultType = dynamic_cast<const ArrayType *>(norm.resultType());
    if (rowsType == nullptr || resultType == nullptr || resultType->elemType() == nullptr) {
        refuse("array.stack", "the operand and the answer are arrays with a stated element type");
    }
    Array *rows              = norm.hostArray(0);
    const ArrayType *rowType = asArrayType(rowsType->elemType());
    if (rowType == nullptr) {
        const slot_t answer = toSlot(rows);
        retainReturnedValue(answer);
        return answer;
    }
    const uint64_t count = rows->numel();
    std::vector<int64_t> rowShape;
    if (count == 0) {
        for (const ExtentForm &extent : rowType->extents()) {
            rowShape.push_back(extent.evaluate({}).value_or(0));
        }
    } else {
        const Array *first = fromSlot<Array *>(rows->getSlot(0));
        if (first == nullptr) {
            refuse("array.stack", "row 0 is not an array");
        }
        rowShape = first->shapeVector();
        for (uint64_t i = 1; i < count; ++i) {
            const Array *row = fromSlot<Array *>(rows->getSlot(i));
            if (row == nullptr) {
                refuse("array.stack", std::format("row {} is not an array", i));
            }
            bool same = row->rank() == rowShape.size();
            for (size_t d = 0; same && d < rowShape.size(); ++d) {
                same = row->shapeSpan()[d] == rowShape[d];
            }
            if (!same) {
                refuse(
                    "array.stack",
                    std::format(
                        "the rows of a stack are all the same shape: row {} has shape {} and row 0 "
                        "has shape {}",
                        i,
                        shapeText(row->shapeSpan()),
                        shapeText(rowShape)));
            }
        }
    }
    uint64_t rowNumel = 1;
    for (int64_t extent : rowShape) {
        rowNumel *= static_cast<uint64_t>(extent);
    }
    std::vector<int64_t> answerShape;
    answerShape.reserve(rowShape.size() + 1);
    answerShape.push_back(static_cast<int64_t>(count));
    answerShape.insert(answerShape.end(), rowShape.begin(), rowShape.end());
    Array *answer = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        resultType,
        answerShape);
    rows                    = norm.hostArray(0);
    const uint64_t rowBytes = rowNumel * answer->elementSize();
    for (uint64_t i = 0; i < count; ++i) {
        const Array *row = fromSlot<Array *>(rows->getSlot(i));
        if (row == nullptr) {
            refuse("array.stack", std::format("row {} is not an array", i));
        }
        const bool copiesBytes = answer->isCompact() && row->isCompact() &&
                                 row->byteSize() == rowBytes &&
                                 (row->elemType() == answer->elemType() ||
                                  ((row->elemType() == nullptr || answer->elemType() == nullptr) &&
                                   row->elemTypeCode() == answer->elemTypeCode() &&
                                   row->elementSize() == answer->elementSize()));
        if (copiesBytes) {
            if (rowBytes != 0) {
                std::memcpy(
                    answer->rawData() + i * rowBytes,
                    row->rawData(),
                    static_cast<size_t>(rowBytes));
            }
            continue;
        }
        if (!answer->isSlots() || !row->isSlots()) {
            refuse(
                "array.stack",
                std::format(
                    "row {} does not store its elements the way the answer stores them",
                    i));
        }
        for (uint64_t j = 0; j < rowNumel; ++j) {
            answer->setSlot(i * rowNumel + j, row->getSlot(j), resultType);
        }
    }
    return toSlot(answer);
}

/// `array:to_bytes`: the elements as little-endian bytes in row-major order, the array's own
/// bytes.
slot_t __array_to_bytes__(ArgsView &, ArgsView &norm, Context &) {
    const Array *input = norm.hostArray(0);
    if (!input->isCompact()) {
        refuse("array.to_bytes", "the elements are not plain data");
    }
    const std::string_view bytes(
        reinterpret_cast<const char *>(input->rawData()),
        input->byteSize());
    return toSlot(
        BytesObject::fromAt(
            std::source_location::current(),
            bytes,
            camel::rt::detail::valueAllocator()));
}

// ---- reductions along an axis ----

slot_t __array_sum_axis__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return axisKernel<Reduce::Sum>(with, norm, ctx);
}
slot_t __array_mean_axis__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return axisKernel<Reduce::Mean>(with, norm, ctx);
}
slot_t __array_min_axis__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return axisKernel<Reduce::Min>(with, norm, ctx);
}
slot_t __array_max_axis__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return axisKernel<Reduce::Max>(with, norm, ctx);
}
slot_t __array_argmax_axis__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return axisKernel<Reduce::ArgMax>(with, norm, ctx);
}
slot_t __array_argmin_axis__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return axisKernel<Reduce::ArgMin>(with, norm, ctx);
}
