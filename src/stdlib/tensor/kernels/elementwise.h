// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Elementwise kernels: unary maps, broadcasting binary arithmetic,
 * broadcasting comparisons, select (`where`), and dtype casts.
 *
 * Operands are described by `Operand`, a non-owning view of a typed buffer
 * with a shape. A Camel scalar becomes a rank-0 operand pointing at a local
 * value, so scalar/tensor mixes go through the same broadcasting path as
 * tensor/tensor operations.
 *
 * Broadcasting follows NumPy: shapes are right-aligned and each pair of
 * extents must be equal or contain a 1.
 */

#pragma once

#include "../tensor.h"

#include <span>

namespace camel::tensor::kernels {

/// Non-owning view of a contiguous typed buffer.
struct Operand {
    const void *data = nullptr;
    type::TypeCode dtype = type::TypeCode::Int32;
    std::span<const int64_t> shape;
    /// True for a Camel scalar: a value, not a tensor. It takes the other operand's element
    /// type when the two meet (design principles 7.1, the literal takes its context), so a
    /// `2.0` in `x * 2.0` never turns an f32 tensor into an f64 one.
    bool scalar = false;

    static Operand of(const Array *tensor) {
        return {tensor->rawData(), tensor->dtype(), tensor->shapeSpan(), false};
    }
};

/// Scalar storage for a rank-0 operand built from a Camel scalar.
///
/// The union has a member for every scalar type an operator takes, the two reduced-precision
/// floats and every integer width included: beside a tensor the scalar takes the element type the
/// operator declares (design principles 7.1), and a kernel computing in that element type reads
/// the operand where it lies (`asDType` hands the caller the operand's own bytes when the two
/// dtypes agree), so an i8 or an f16 scalar has to be stored at its own width and pattern. Stored
/// through a wider member it is not that value: a bool writes 0 or 1 into the low byte, which read
/// as an element of the type is the pattern 0x0001 - the smallest bf16 subnormal, 9.18e-40 - and
/// never the number written.
struct ScalarOperand {
    union Value {
        double d;
        float f;
        int8_t i8;
        int16_t i16;
        int32_t i32;
        int64_t i;
        uint8_t u8;
        uint16_t u16;
        uint32_t u32;
        uint64_t u64;
        bool_t b;
        rtdata::BFloat16 bf16;
        rtdata::Float16 f16;
        /// Written out because the two reduced-precision members carry an initialiser of their
        /// own, which deletes the union's implicit default constructor; the operand starts as the
        /// element zero of the type the caller names in `dtype`.
        Value() : bf16() {}
    } value;
    type::TypeCode dtype = type::TypeCode::Int32;

    /// Builds the operand from a Camel numeric slot of type `code`, keeping `code` as written.
    static ScalarOperand fromSlot(type::TypeCode code, slot_t slot);
    Operand view() const { return {&value, dtype, {}, true}; }
};

enum class UnaryOp {
    Neg,
    Abs,
    Exp,
    Log,
    Sqrt,
    Rsqrt,
    Sigmoid,
    Tanh,
    Relu,
    Gelu, // tanh approximation
    Erf,
    Erfc,
    /// `!x` on a mask: the one unary operator that is not arithmetic. It is dtype-preserving and
    /// produces a bool, and it exists so that `a !== b` on arrays can be written `!(a === b)` --
    /// the same decomposition the scalar `!=` takes once its own `ne` arms are gone. Appended
    /// last: the name table in elementwise_ops.cpp is indexed by this enumerator.
    Not,
};

enum class BinaryOp {
    Add,
    Sub,
    Mul,
    Div,
    Pow,
    Max,
    Min,
    /// The remainder `%`. The language's `%` is the truncated remainder
    /// (`camel::utils::remainder`, int_div.h), so on a floating element type it is `fmod`: its
    /// result takes the sign of the left operand, with no flooring, the same definition the
    /// integer element types already have. Appended last: the operator name table in
    /// elementwise_ops.cpp is indexed by this enumerator.
    Mod,
};

enum class CompareOp {
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Equal,
    NotEqual,
};

/// True when the unary op always produces a floating element type (transcendentals, sqrt, ...):
/// f32 for an f32 or integer input, f64 for an f64 one.
bool unaryProducesFloat(UnaryOp op);
/// No binary op changes the element type: an integer tensor's `+ - * / % ^` result is that
/// integer width (`int_div.h` defines their wrap, quotient, remainder and power), and a float
/// tensor's is its own width.

/// Result shape of broadcasting `lhs` with `rhs`. Throws std::invalid_argument on conflict.
Shape broadcastShapes(std::span<const int64_t> lhs, std::span<const int64_t> rhs);

Tensor unary(UnaryOp op, const Array *input, mm::IAllocator &allocator);

/// dst[i] = op(src[i]) for float data (src may equal dst), split across threads, with the
/// per-ISA loop `unary` itself uses. A kernel that applies a math function inside a larger
/// computation (softmax's exp) calls this so that it gives the bits the operator gives.
void unaryF32(UnaryOp op, const float *src, float *dst, int64_t count);

/// Result dtype is the element type both operands are computed in: the tensor's own element type,
/// integer or float (no binary operator changes the width). A scalar operand takes the other
/// operand's element type.
Tensor binary(BinaryOp op, Operand lhs, Operand rhs, mm::IAllocator &allocator);

/// Result dtype is bool. Operands are compared in their promoted dtype.
Tensor compare(CompareOp op, Operand lhs, Operand rhs, mm::IAllocator &allocator);

/// out = cond ? lhs : rhs, broadcasting all three. `cond` is read as bool.
Tensor where(Operand cond, Operand lhs, Operand rhs, mm::IAllocator &allocator);

/// Converts to another storage dtype. Returns a copy even when the dtype matches.
Tensor cast(const Array *input, type::TypeCode dtype, mm::IAllocator &allocator);

/// Fills a new tensor with `value` converted to `dtype`.
Tensor
full(type::TypeCode dtype, std::span<const int64_t> shape, double value, mm::IAllocator &allocator);

/// Fills a new integer tensor with an integer `value`: the bits are the value's own 64, converted
/// to `dtype`'s width, so `fullInteger(Int64, [2], 9007199254740993)` keeps the integer that
/// `full`'s `double` would round. Unsupported for floating and complex dtypes.
Tensor fullInteger(
    type::TypeCode dtype, std::span<const int64_t> shape, int64_t value, mm::IAllocator &allocator);

} // namespace camel::tensor::kernels
