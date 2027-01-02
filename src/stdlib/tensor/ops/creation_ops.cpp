// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Tensor creation operators. Shape arguments are int[] values; when their
 * contents are constant (export time) the result shape is known statically,
 * otherwise only the rank is unknown. Random operators and `seed` touch the
 * module RNG and are therefore not pure.
 */

#include "../interop.h"
#include "../kernels/elementwise.h"
#include "../kernels/layout.h"
#include "camel/core/array_convert.h"
#include "camel/core/context/context_fwd.h"
#include "catalog.h"
#include "support.h"

#include <source_location>

namespace camel::tensor::ops {

using namespace camel::core::type;
namespace k = camel::tensor::kernels;

namespace {

/// Result type of an operator whose shape is given by argument `index`.
std::optional<StaticShape> shapeFromArg(const InferContext &ctx, size_t index) {
    if (auto values = ctx.constInts(index)) {
        return StaticShape(values->begin(), values->end());
    }
    // A shape written in place with computed extents, `[n, 3]`: the rank and the constant
    // extents are known, a computed extent is not.
    if (auto partial = ctx.partialInts(index)) {
        StaticShape shape;
        for (const auto &extent : *partial) {
            shape.push_back(extent && *extent >= 0 ? std::optional<int64_t>(*extent) : std::nullopt);
        }
        return shape;
    }
    return std::nullopt;
}

/// The element type a creation operator's call settled on (`OpDef::elementFromCall`): the
/// result type its node carries.
TypeCode resultElement(ArgsView &norm) {
    const ArrayType *array = asArrayType(valueTypeOf(norm.resultType()));
    return array != nullptr && array->elemType() != nullptr ? array->elemTypeCode()
                                                            : TypeCode::Float32;
}

/// The result of an operator whose shape is argument 0 and whose element type is the call's.
InferFn shapedInferFromCall() {
    return [](const InferContext &ctx) -> std::optional<Type *> {
        if (!ctx.callElement()) {
            return std::nullopt;
        }
        return tensorOf(ctx.callElement(), shapeFromArg(ctx, 0));
    };
}

slot_t zerosKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("zeros", [&] {
        return wrap(
            norm.resultType(),
            Tensor(createTensor(resultElement(norm), shapeArg(norm, 0), resultAllocator(), true)));
    });
}

slot_t onesKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("ones", [&] {
        return wrap(
            norm.resultType(),
            k::full(resultElement(norm), shapeArg(norm, 0), 1.0, resultAllocator()));
    });
}

/// True for the eight integer widths a tensor stores. A `bool` is a tensor element too, but it is
/// not a number, so `full`'s `is_numeric` never gives it an element type.
bool integerElementType(TypeCode code) {
    switch (code) {
    case TypeCode::Int8:
    case TypeCode::Int16:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::UInt8:
    case TypeCode::UInt16:
    case TypeCode::UInt32:
    case TypeCode::UInt64:
        return true;
    default:
        return false;
    }
}

slot_t fullKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("full", [&] {
        const TypeCode element   = resultElement(norm);
        const TypeCode valueCode = norm.type(1)->code();
        // The value is what every position of the answer is. When it and the element are both
        // integers the fill reads the value where it lies, so the 64 bits of an `int` or `u64`
        // survive (`full([2], 9007199254740993)` is that integer); the `double` the floating path
        // takes would round it. A floating value, and an element type that is not an integer
        // width (a complex element, say), takes the number converted once, as `k::full` does.
        if (integerElementType(valueCode) && integerElementType(element)) {
            return wrap(
                norm.resultType(),
                k::fullInteger(
                    element,
                    shapeArg(norm, 0),
                    scalarToInt64(valueCode, norm.slot(1)),
                    resultAllocator()));
        }
        return wrap(
            norm.resultType(),
            k::full(element, shapeArg(norm, 0), numberArg(norm, 1), resultAllocator()));
    });
}

std::optional<Type *> fullInfer(const InferContext &ctx) {
    // `full`'s element type is the value's (`full::<T>(shape, value: T)`): the call states it, the
    // position gives it, or the value argument is it. The context carries the first two; the
    // value's type is the answer for a reader that infers a call it wrote without one.
    const std::optional<TypeCode> element =
        ctx.callElement() ? ctx.callElement() : std::optional<TypeCode>(ctx.type(1)->code());
    return tensorOf(*element, shapeFromArg(ctx, 0));
}

slot_t eyeKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel(
        "eye",
        [&] {
            Array *identity        = k::eye(intArg(norm, 0), resultAllocator()).take();
            const TypeCode element = resultElement(norm);
            if (element != identity->dtype()) {
                identity = camel::core::convertArrayElements(
                    identity,
                    element,
                    resultAllocator(),
                    std::source_location::current());
            }
            return wrap(norm.resultType(), Tensor(identity));
        });
}

std::optional<Type *> eyeInfer(const InferContext &ctx) {
    if (!ctx.callElement()) {
        return std::nullopt;
    }
    const std::optional<int64_t> n = ctx.constInt(0);
    return tensorOf(ctx.callElement(), StaticShape{n, n});
}

const std::vector<ParamSpec> kShapeParam = {{"shape", ParamKind::IntArray}};

} // namespace

std::vector<OpDef> creationOps() {
    std::vector<OpDef> defs;
    defs.push_back(OpDef{
        .name            = "zeros",
        .exports         = {"zeros"},
        .params          = kShapeParam,
        .resultDoc       = "T[...]",
        .infer           = shapedInferFromCall(),
        .kernel          = &zerosKernel,
        .traits          = {},
        .elementFromCall = true});
    defs.push_back(OpDef{
        .name            = "ones",
        .exports         = {"ones"},
        .params          = kShapeParam,
        .resultDoc       = "T[...]",
        .infer           = shapedInferFromCall(),
        .kernel          = &onesKernel,
        .traits          = {},
        .elementFromCall = true});
    defs.push_back(
        OpDef{
            .name            = "full",
            .exports         = {"full"},
            .params          = {{"shape", ParamKind::IntArray}, {"value", ParamKind::Number}},
            .resultDoc       = "T[...]",
            .infer           = fullInfer,
            .kernel          = &fullKernel,
            .traits          = {},
            .elementFromCall = true,
            .elementParam    = 1});
    defs.push_back(OpDef{
        .name            = "eye",
        .exports         = {"eye"},
        .params          = {{"n", ParamKind::Int}},
        .resultDoc       = "T[...]",
        .infer           = eyeInfer,
        .kernel          = &eyeKernel,
        .traits          = {},
        .elementFromCall = true});
    return defs;
}

} // namespace camel::tensor::ops
