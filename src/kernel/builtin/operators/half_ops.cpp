// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The implementations behind half_ops.h: one arithmetic path for both reduced-precision types.
 * Every operation widens its operands to f32, computes there, and rounds the result once into
 * the element type, which is the path the tensor kernels state (modules/tensor/dtype.h).
 */

#include "half_ops.h"

#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/half.h"

#include <cmath>
#include <functional>

using namespace camel::core::context;
using namespace camel::core::error;
using namespace camel::core::rtdata;

namespace {

template <typename Half> float operand(ArgsView &norm, size_t index) {
    return halfToFloat<Half>(norm.slot(index));
}

/// A binary operation: widen both operands, compute in f32, round once into the element type.
template <typename Half>
slot_t binary(ArgsView &norm, const std::function<float(float, float)> &op) {
    return halfFromFloat<Half>(op(operand<Half>(norm, 0), operand<Half>(norm, 1)));
}

template <typename Half>
slot_t comparison(ArgsView &norm, const std::function<bool(float, float)> &op) {
    return toSlot(Bool(op(operand<Half>(norm, 0), operand<Half>(norm, 1))));
}

} // namespace
// ---- bf16 (`bf`) ----------------------------------------------------------------------------

slot_t __builtin__add_bfbf__(ArgsView &, ArgsView &norm, Context &) {
    return binary<BFloat16>(norm, [](float a, float b) { return a + b; });
}
slot_t __builtin__sub_bfbf__(ArgsView &, ArgsView &norm, Context &) {
    return binary<BFloat16>(norm, [](float a, float b) { return a - b; });
}
slot_t __builtin__mul_bfbf__(ArgsView &, ArgsView &norm, Context &) {
    return binary<BFloat16>(norm, [](float a, float b) { return a * b; });
}
slot_t __builtin__div_bfbf__(ArgsView &, ArgsView &norm, Context &) {
    return binary<BFloat16>(norm, [](float a, float b) { return a / b; });
}
slot_t __builtin__pow_bfbf__(ArgsView &, ArgsView &norm, Context &) {
    return binary<BFloat16>(norm, [](float a, float b) { return std::pow(a, b); });
}
slot_t __builtin__neg_bf__(ArgsView &, ArgsView &norm, Context &) {
    return halfFromFloat<BFloat16>(-operand<BFloat16>(norm, 0));
}

slot_t __builtin__eq_bf__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<BFloat16>(norm, [](float a, float b) { return a == b; });
}
slot_t __builtin__ne_bf__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<BFloat16>(norm, [](float a, float b) { return a != b; });
}
slot_t __builtin__lt_bf__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<BFloat16>(norm, [](float a, float b) { return a < b; });
}
slot_t __builtin__le_bf__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<BFloat16>(norm, [](float a, float b) { return a <= b; });
}
slot_t __builtin__gt_bf__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<BFloat16>(norm, [](float a, float b) { return a > b; });
}
slot_t __builtin__ge_bf__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<BFloat16>(norm, [](float a, float b) { return a >= b; });
}
// ---- f16 (`f6`) -----------------------------------------------------------------------------

slot_t __builtin__add_f6f6__(ArgsView &, ArgsView &norm, Context &) {
    return binary<Float16>(norm, [](float a, float b) { return a + b; });
}
slot_t __builtin__sub_f6f6__(ArgsView &, ArgsView &norm, Context &) {
    return binary<Float16>(norm, [](float a, float b) { return a - b; });
}
slot_t __builtin__mul_f6f6__(ArgsView &, ArgsView &norm, Context &) {
    return binary<Float16>(norm, [](float a, float b) { return a * b; });
}
slot_t __builtin__div_f6f6__(ArgsView &, ArgsView &norm, Context &) {
    return binary<Float16>(norm, [](float a, float b) { return a / b; });
}
slot_t __builtin__pow_f6f6__(ArgsView &, ArgsView &norm, Context &) {
    return binary<Float16>(norm, [](float a, float b) { return std::pow(a, b); });
}
slot_t __builtin__neg_f6__(ArgsView &, ArgsView &norm, Context &) {
    return halfFromFloat<Float16>(-operand<Float16>(norm, 0));
}

slot_t __builtin__eq_f6__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<Float16>(norm, [](float a, float b) { return a == b; });
}
slot_t __builtin__ne_f6__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<Float16>(norm, [](float a, float b) { return a != b; });
}
slot_t __builtin__lt_f6__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<Float16>(norm, [](float a, float b) { return a < b; });
}
slot_t __builtin__le_f6__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<Float16>(norm, [](float a, float b) { return a <= b; });
}
slot_t __builtin__gt_f6__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<Float16>(norm, [](float a, float b) { return a > b; });
}
slot_t __builtin__ge_f6__(ArgsView &, ArgsView &norm, Context &) {
    return comparison<Float16>(norm, [](float a, float b) { return a >= b; });
}

