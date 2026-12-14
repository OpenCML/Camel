// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Shared helpers for operator VJP rules (see vjp.h).
 */

#include "vjp.h"

#include "camel/core/error/runtime.h"
#include "camel/core/tags.h"

#include "../attrs.h"
#include "../dtype.h"
#include "../type.h"
#include "op_def.h"
#include "registry.h"

#include "camel/core/operator_names.h"
#include <array>
#include <stdexcept>
#include <string>

namespace camel::tensor::ops {

namespace {

/// True when `type` states the element type of a *tensor*: an array — at a rank, or with none
/// fixed, which is what a bare `Tensor` is — whose innermost element is a numeric scalar a tensor
/// kernel has. The undetermined array (`Tensor`, the alias's transitional spelling) states none,
/// and a node declared with it is specialized at an element type no kernel can read --
/// `tensor:subtract` on one answers "Unsupported Tensor dtype" at run time.
///
/// A scalar is not a tensor and never states a tensor's element type. `:op/div_d` answers
/// `float64`, which is a numeric scalar, so a rule that scales a gradient by a count and names
/// the scaling node among the inputs handed the gradient node the scalar's type: the node's value
/// was the `[3, 2]` tensor and its declared type was one number, so the reader that reads it by
/// its type (`tensor:sum_to`, which takes its operand for an array) found the element where the
/// tensor was and refused -- `sum_to: the target extents [] are not a suffix of the tensor's shape
/// [3, 2]`, the wall behind every red the f64 arm uncovered.
bool statesTensorElementType(const type::Type *type) {
    if (type == nullptr || type->code() != type::TypeCode::Array) {
        return false;
    }
    const type::Type *elem = type;
    while (elem != nullptr && elem->code() == type::TypeCode::Array) {
        elem = type::asArrayType(elem)->elemType();
    }
    return elem != nullptr && isSupportedTensorScalar(elem->code());
}

/// The type a gradient node takes when the rule names the value the node is the gradient of: the
/// tangent type of that value, which is the value's own type for anything a tensor kernel can read
/// (an array states its element type already), and the element type the value's kind states when
/// its own type leaves it out. A gradient is made of the element type of the value it is the
/// gradient of (design principles 9.9), and the undetermined array states none: a node declared
/// with it is specialized at an element type no kernel can read -- `tensor:subtract` on one answers
/// "Unsupported Tensor dtype" at run time. `nullptr` means the value has no tensor tangent, and the
/// caller falls back to the rule's other inputs.
type::Type *vjpTensorType(const VjpBuilder &builder, vjp_node_t value) {
    type::Type *type = builder.nodeType(value);
    if (statesTensorElementType(type)) {
        return type;
    }
    // The machinery's own question: does a value of this type need a gradient channel at all
    // (`machineryTangentTypeOf`) -- not the gradient type a user's parameter gets.
    type::Type *tangent = camel::core::machineryTangentTypeOf(type);
    return statesTensorElementType(tangent) ? tangent : nullptr;
}

/// The type a gradient node takes when the rule does not name the value it is the gradient of: the
/// type of the first input that states one. A gradient is made of the element type of the value it
/// is the gradient of (design principles 9.9), and a rule's first input is the output gradient or
/// an operand of the forward node, which states the same one.
///
/// Two fallbacks follow for a node whose inputs are not tensors. An array whose own type leaves its
/// element type out (`Tensor`, the alias's transitional spelling) answers with its tangent type,
/// which is where its element type is; it is an array, so a rule that also names a scalar operand
/// still types its node from the value that is a tensor. Scalars alone answer with the first
/// input's own tangent type: the rule built the node out of scalars (the exponent of a power
/// lowered by one, a count), the node is that scalar, and the tangent of a scalar is a scalar of
/// the same width. `nullptr` means no input answers at all.
type::Type *gradientTypeFrom(const VjpBuilder &builder, std::span<const vjp_node_t> inputs) {
    for (vjp_node_t input : inputs) {
        type::Type *type = builder.nodeType(input);
        if (statesTensorElementType(type)) {
            return type;
        }
    }
    for (vjp_node_t input : inputs) {
        if (type::Type *tangent = camel::core::machineryTangentTypeOf(builder.nodeType(input));
            tangent != nullptr && tangent->code() == type::TypeCode::Array) {
            return tangent;
        }
    }
    for (vjp_node_t input : inputs) {
        if (type::Type *tangent = camel::core::machineryTangentTypeOf(builder.nodeType(input))) {
            return tangent;
        }
    }
    return nullptr;
}

/// Refuses a gradient node that no input gives an element type: the node's value would be declared
/// at an element type no tensor kernel can read, so the rule is refused by name here, where the
/// node was built, rather than left for a kernel to read the wrong way.
[[noreturn]] void refuseUntypedGradient(std::string_view uri) {
    throw std::logic_error(
        "vjp: the gradient node of '" + std::string(uri) + "' has no tensor element type");
}

} // namespace

bool isTensorNode(const VjpBuilder &builder, vjp_node_t node) {
    return isTensorType(builder.nodeType(node));
}

bool hasTensorAdjoint(
    const VjpBuilder &builder, const VjpCall &call, vjp_node_t input, std::string_view what) {
    const type::Type *type = builder.nodeType(input);
    if (type == nullptr || isTensorType(type)) {
        return true;
    }
    if (builder.isActive(input)) {
        refuseVjp(
            call,
            std::string(what) + " is a value of type '" + type->toString() +
                "', and a tensor here is a numeric array: this module converts such a container by "
                "flattening it, but no operator carries a tensor's gradient back into one, so that "
                "value's gradient would be dropped silently. Convert a numeric array, a tensor "
                "parameter or a slice of one instead");
    }
    return false;
}

bool isFloatNode(const VjpBuilder &builder, vjp_node_t node) {
    const type::Type *t = builder.nodeType(node);
    return t && (t->code() == type::TypeCode::Float64 || t->code() == type::TypeCode::Float32);
}

void requireVjpInputs(const VjpCall &call, size_t minimum, size_t maximum) {
    if (call.inputs.size() < minimum || call.inputs.size() > maximum) {
        throw std::runtime_error("VJP rule input-count mismatch for " + std::string(call.uri));
    }
}

vjp_node_t addTensorOper(
    VjpBuilder &builder,
    std::string_view uri,
    std::initializer_list<vjp_node_t> inputs,
    attr::AttrSetId attrs) {
    const std::span<const vjp_node_t> span(inputs.begin(), inputs.size());
    type::Type *type = gradientTypeFrom(builder, span);
    if (type == nullptr) {
        refuseUntypedGradient(uri);
    }
    return builder.addOper(type, uri, span, attrs);
}

vjp_node_t
addTensorComparison(VjpBuilder &builder, std::string_view uri, vjp_node_t lhs, vjp_node_t rhs) {
    const auto *def = OpRegistry::instance().find(uri);
    const std::array types{builder.nodeType(lhs), builder.nodeType(rhs)};
    const auto result = def ? def->infer(InferContext(types)) : std::nullopt;
    if (!result || !*result)
        throw std::logic_error(
            "vjp: cannot infer comparison result for '" + std::string(uri) + "'");
    return builder.addOper(*result, uri, std::array{lhs, rhs});
}

namespace {

/// The type a gradient node that is the gradient *of* `primal` takes: that value's tangent type
/// when it has a tensor one, otherwise the first input that states one, otherwise the tangent type
/// of the first input that has one (a node built out of scalars is that scalar), otherwise nothing
/// -- and the rule is refused by name rather than given a node no kernel can read.
type::Type *gradientTypeFor(
    const VjpBuilder &builder,
    vjp_node_t primal,
    std::span<const vjp_node_t> inputs) {
    if (type::Type *type = vjpTensorType(builder, primal)) {
        return type;
    }
    return gradientTypeFrom(builder, inputs);
}

} // namespace

vjp_node_t addTensorOperFor(
    VjpBuilder &builder,
    vjp_node_t primal,
    std::string_view uri,
    std::initializer_list<vjp_node_t> inputs,
    attr::AttrSetId attrs) {
    const std::span<const vjp_node_t> span(inputs.begin(), inputs.size());
    type::Type *type = gradientTypeFor(builder, primal, span);
    if (type == nullptr) {
        refuseUntypedGradient(uri);
    }
    return builder.addOper(type, uri, span, attrs);
}

vjp_node_t addTensorOperFor(
    VjpBuilder &builder,
    vjp_node_t primal,
    std::string_view uri,
    std::span<const vjp_node_t> inputs,
    attr::AttrSetId attrs) {
    type::Type *type = gradientTypeFor(builder, primal, inputs);
    if (type == nullptr) {
        refuseUntypedGradient(uri);
    }
    return builder.addOper(type, uri, inputs, attrs);
}

vjp_node_t addFloatOper(
    VjpBuilder &builder, std::string_view uri, std::initializer_list<vjp_node_t> inputs) {
    return builder.addOper(
        type::Type::Float64(),
        uri,
        std::span<const vjp_node_t>(inputs.begin(), inputs.size()));
}

type::Type *shapeListType(const VjpBuilder &builder, vjp_node_t value) {
    static type::ArrayType *open = type::ArrayType::create(type::Type::Int64());
    const type::Type *type       = builder.nodeType(value);
    if (type == nullptr) {
        return open;
    }
    const auto facts = camel::tensor::tensorFactsOf(type);
    if (!facts.shape) {
        return open;
    }
    // `shape(x)` has one entry per axis: when the rank is a fact, the list's length is too. That
    // length is what a reader of the list needs (`sum_to` counts the axes it keeps), and the
    // numbers are the value, computed where the value is.
    const int64_t rank = static_cast<int64_t>(facts.shape->size());
    return type::ArrayType::create(type::Type::Int64(), std::span<const int64_t>(&rank, 1));
}

vjp_node_t staticInt(VjpBuilder &builder, int64_t value) {
    return builder.addStatic(camel::core::rtdata::toSlot<int64_t>(value), type::Type::Int64());
}

vjp_node_t staticBool(VjpBuilder &builder, bool value) {
    return builder.addStatic(camel::core::rtdata::toSlot<bool>(value), type::Type::Bool());
}

vjp_node_t floatGradientAtWidth(VjpBuilder &builder, vjp_node_t value, vjp_node_t gradient) {
    const type::Type *valueType    = builder.nodeType(value);
    const type::Type *gradientType = builder.nodeType(gradient);
    if (valueType == nullptr || gradientType == nullptr) {
        return gradient;
    }
    const type::TypeCode valueCode    = valueType->code();
    const type::TypeCode gradientCode = gradientType->code();
    if (valueCode == gradientCode) {
        return gradient;
    }
    // The two conversions that exist: std:op/dtof is float64 -> f32 (result f32), std:op/ftod is
    // f32 -> float64 (result float64). Both are differentiable themselves.
    if (valueCode == type::TypeCode::Float32 && gradientCode == type::TypeCode::Float64) {
        const std::array<vjp_node_t, 1> inputs{gradient};
        return builder.addOper(
            type::Type::Float32(),
            camel::core::coreOperatorUri("op/dtof"),
            inputs);
    }
    if (valueCode == type::TypeCode::Float64 && gradientCode == type::TypeCode::Float32) {
        const std::array<vjp_node_t, 1> inputs{gradient};
        return builder.addOper(
            type::Type::Float64(),
            camel::core::coreOperatorUri("op/ftod"),
            inputs);
    }
    return gradient;
}

/// The element type a tensor type states, when it states one: the code `tensor:cast_like` would be
/// copying a gradient to. Absence means the type does not say, and the cast is then written.
std::optional<type::TypeCode> tensorElementCode(const type::Type *type) {
    const auto facts = camel::tensor::tensorFactsOf(type);
    return facts.dtype;
}

/// The sum of every element of `gradient`, declared at the element type that tensor states. It is
/// the reduction a scalar operand's cotangent needs: `sum`'s arms are one element type each
/// (`sum_f32` reads f32 with an f64 accumulator and answers f32, indexing.cpp), and the language's
/// signature is `sum::<T>(t: T[...]) => T`, so the answer belongs to the operand's width. Declaring
/// it float64 for an f32 cotangent asked for the f64 arm: the tensor widened, was summed at f64 and
/// narrowed back, which is a round trip through a type the program never used.
vjp_node_t sumAcrossWidth(VjpBuilder &builder, vjp_node_t gradient) {
    const std::optional<type::TypeCode> code = tensorElementCode(builder.nodeType(gradient));
    type::Type *answer =
        code == type::TypeCode::Float32 ? type::Type::Float32() : type::Type::Float64();
    const std::array<vjp_node_t, 1> inputs{gradient};
    return builder.addOper(answer, "tensor:sum", inputs);
}

vjp_node_t tensorCastTo(VjpBuilder &builder, vjp_node_t value, vjp_node_t gradient) {
    type::Type *valueType = builder.nodeType(value);
    if (!statesTensorElementType(valueType)) {
        return gradient;
    }
    if (valueType->code() == type::TypeCode::Array) {
        // A cast to the width the gradient already has is not written: `cast_like` copies the
        // gradient at the element type of `value`, and when the two state one element type the
        // node copies a tensor to the type it has. The gradient of a tensor operand comes back
        // through `sum_to`, whose arms are one element type each (indexing.cpp), so the two widths
        // agree in the ordinary case and the empty cast is what an f32 backward used to carry.
        const std::optional<type::TypeCode> valueCode = tensorElementCode(valueType);
        const std::optional<type::TypeCode> gradientCode =
            tensorElementCode(builder.nodeType(gradient));
        if (valueCode && gradientCode && *valueCode == *gradientCode) {
            return gradient;
        }
        const std::array<vjp_node_t, 2> inputs{gradient, value};
        return builder.addOper(valueType, "tensor:cast_like", inputs);
    }
    // A scalar value: the gradient is a number of the value's own width, converted with the two
    // scalar conversions the graph has (`std:op/dtof`, `std:op/ftod`).
    return floatGradientAtWidth(builder, value, gradient);
}

void accumulateOperand(VjpBuilder &builder, vjp_node_t operand, vjp_node_t gradient) {
    if (isTensorNode(builder, operand)) {
        // `sum_to` takes the target extents themselves (a leading-axis reduction, and the
        // length is the caller's), so the operand's shape is an operand of the reduction -- computed
        // by `tensor:shape` -- and not the operand's own value. The value would have been read for
        // its shape and nothing else, which is the move this operator does not make.
        const vjp_node_t shape = builder.addOper(
            shapeListType(builder, operand),
            "tensor:shape",
            std::span<const vjp_node_t>(&operand, 1));
        // An operator may answer wider than the value its gradient is for: `tensor:sum` answers
        // float64, and a value of type f32 keeps its gradient at its own width (the reduce
        // gradient, gradient_ops.cpp). What is recorded on the value is at the value's width, so
        // the narrowing happens here, on the way in, and not in `sum_to`: `sum_to` is an ordinary
        // tensor operator and does not know whose gradient it is computing, so a cast inside it
        // would be a second copy of the rule.
        builder.accumulateGradient(
            operand,
            tensorCastTo(
                builder,
                operand,
                addTensorOperFor(builder, operand, "tensor:sum_to", {gradient, shape})));
    } else if (isFloatNode(builder, operand)) {
        const vjp_node_t total =
            isTensorNode(builder, gradient) ? sumAcrossWidth(builder, gradient) : gradient;
        builder.accumulateGradient(operand, floatGradientAtWidth(builder, operand, total));
    }
}

void accumulateMatmulGradients(
    VjpBuilder &builder,
    vjp_node_t lhs,
    vjp_node_t rhs,
    vjp_node_t dy,
    attr::AttrSetId forwardAttrs) {
    // A strict forward contraction also fixes the accumulation order of each pullback, even
    // when differentiation runs before tensor::fuse has chosen its implementation.
    const auto permissions =
        core::tag::permissionsInEffect(forwardAttrs, 0, core::sem::NumericPolicy::relaxed());
    const auto kernel = !(permissions & core::sem::kReassociate)
                            ? attr::symbol(kCanonicalKernel)
                            : attr::valueOf(forwardAttrs, kernelAttrKey());
    const attr::AttrSetId attrs =
        kernel == attr::kNoValue ? attr::kNoAttrs : attr::single(kernelAttrKey(), kernel);
    builder.accumulateGradient(
        lhs,
        addTensorOperFor(builder, lhs, "tensor:matmul_grad_lhs", {dy, lhs, rhs}, attrs));
    builder.accumulateGradient(
        rhs,
        addTensorOperFor(builder, rhs, "tensor:matmul_grad_rhs", {dy, lhs, rhs}, attrs));
}

vjp_node_t reluGradient(VjpBuilder &builder, vjp_node_t output, vjp_node_t dy) {
    // relu'(x) is 1 where the output is positive and 0 elsewhere, and the mask that says so is a
    // bool array: a bool array beside a float one is a pair no operator computes in (design
    // principles 5.1), so the conversion the multiplication needs is written. The element type is
    // not a name this rule can state - it serves f32 and f64 models alike - so the gradient names
    // it and `cast_like` puts the mask at that type: 0 and 1, read as the gradient's numbers.
    const vjp_node_t mask =
        addTensorComparison(builder, "tensor:gt", output, builder.addStaticFloat(0.0));
    const vjp_node_t selected =
        addTensorOperFor(builder, dy, "tensor:cast_like", {mask, dy});
    return addTensorOper(builder, "tensor:multiply", {selected, dy});
}

void setVjp(std::vector<OpDef> &defs, std::string_view name, VjpFn rule) {
    for (OpDef &def : defs) {
        if (def.name == name) {
            def.vjp = rule;
            return;
        }
    }
    throw std::logic_error("setVjp: no operator definition named " + std::string(name));
}

void refuseVjp(const VjpCall &call, std::string_view reason) {
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        {"autodiff: cannot differentiate operator '" + std::string(call.uri) + "': " +
         std::string(reason)},
        "",
        nullptr,
        camel::core::error::ExecutionSiteHint{
            .cachedOrigin = static_cast<camel::source::origin_id_t>(call.origin)});
}

} // namespace camel::tensor::ops
