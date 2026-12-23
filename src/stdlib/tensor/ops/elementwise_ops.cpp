// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Elementwise operators: broadcasting arithmetic and comparison (tensor with
 * tensor or scalar), unary maps, `where`, and the element-wise type conversions.
 *
 * Operators are generated from small tables so that one kernel wrapper and
 * one inference function serve each family. Binary operators require at
 * least one tensor operand; scalar-with-scalar arithmetic stays with the
 * builtin scalar operators.
 */

#include "../attrs.h"
#include "../kernels/elementwise.h"
#include "catalog.h"
#include "cost.h"
#include "support.h"

namespace camel::tensor::ops {

using namespace camel::core::type;
namespace k = camel::tensor::kernels;

namespace {

constexpr std::string_view binaryName(k::BinaryOp op) {
    constexpr std::string_view names[] =
        {"add", "subtract", "multiply", "divide", "pow", "maximum", "minimum", "mod"};
    return names[static_cast<size_t>(op)];
}

constexpr std::string_view compareName(k::CompareOp op) {
    constexpr std::string_view names[] = {"lt", "le", "gt", "ge", "strict_eq", "strict_neq"};
    return names[static_cast<size_t>(op)];
}

constexpr std::string_view unaryName(k::UnaryOp op) {
    constexpr std::string_view names[] = {
        "neg", "abs", "exp", "log", "sqrt", "rsqrt", "sigmoid", "tanh", "relu", "gelu", "erf", "erfc", "not"};
    return names[static_cast<size_t>(op)];
}

template <k::BinaryOp Op> slot_t binaryKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel(binaryName(Op), [&] {
        k::ScalarOperand lhsScalar{}, rhsScalar{};
        const auto lhs = operandArg(norm, 0, lhsScalar);
        const auto rhs = operandArg(norm, 1, rhsScalar);
        return wrap(norm.resultType(), k::binary(Op, lhs, rhs, resultAllocator()));
    });
}

template <k::CompareOp Op> slot_t compareKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel(compareName(Op), [&] {
        k::ScalarOperand lhsScalar{}, rhsScalar{};
        const auto lhs = operandArg(norm, 0, lhsScalar);
        const auto rhs = operandArg(norm, 1, rhsScalar);
        return wrap(norm.resultType(), k::compare(Op, lhs, rhs, resultAllocator()));
    });
}

template <k::UnaryOp Op> slot_t unaryKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel(unaryName(Op), [&] {
        // `allowArray` is what lets a mask in: every other unary operator's operand is already a
        // numeric array (`isTensorType`), so for them the flag changes nothing.
        return wrap(
            norm.resultType(), k::unary(Op, tensorArg(norm, 0, true), resultAllocator()));
    });
}

bool isTensorArg(const InferContext &ctx, size_t index) {
    return isTensorType(ctx.type(index));
}

/// Whether a scalar argument is a constant whose value inference can see: a literal written in
/// place, or a local variable the compiler folded to one. It is not a scalar whose type is its
/// own - a parameter (`a: float`), a conversion (`float(i)`), the result of an arithmetic on
/// them - which is the scalar design principles 5.1 refuses beside a tensor.
bool isConstantScalar(const InferContext &ctx, size_t index) {
    return ctx.constNumber(index).has_value() || ctx.constInt(index).has_value() ||
           ctx.constBool(index).has_value();
}

/// The type an operator with a tensor and a scalar computes in when the scalar does not have the
/// element type: the element type itself for a float tensor, and f32 for an integer or bool one
/// (there is no bool arithmetic, and a float meeting an integer tensor has always computed in
/// f32). Reported as the conversion to write.
TypeCode computedElementType(TypeCode element, TypeCode scalar) {
    if (isFloatingTensorType(element)) {
        return element;
    }
    return isFloatingTensorType(scalar) ? TypeCode::Float32 : element;
}

/// The element type a binary operator's two operands are computed in: one element type, because a
/// tensor operator computes in its element type and there is no implicit conversion between
/// numeric types (design principles 5.1). A scalar operand has the tensor's element type, and a
/// scalar of another type is refused, not converted: a value whose type is its own (`a: float`) is
/// an error, the same rule as `f32 * f64` between two scalars, and the report names the conversion
/// to write. A literal takes the element type before the operator is resolved - `x * 2.0` and
/// `add(x, 2.0)` alike - so what is left at a call the program wrote is a value. A constant that
/// still arrives with a type of its own is one the literal rule could not reach: a literal the
/// element type holds no form of (a `bool` tensor's arithmetic is f32) or one written inside a
/// generic function, whose element type is open where the literal is typed and fixed only at
/// instantiation. The operator then keeps the answer it always gave, and the kernel reads the
/// constant in the element type - the narrowing is a defect the literal rule does not yet cover,
/// not a value to report. A pass that reads the graph again infers without `sourceLevel` and keeps
/// that tolerance for every operand alike, because the program was compiled under it (a generic
/// body is inferred with open element types).
/// Two tensor operands state the element type they compute in, and the pair is refused when the
/// two differ - `f32[..] * f64[..]` and `f32[..] * bool[..]` alike match no arm whether the
/// extents are known or open, and the report names the conversion to write
/// (refuseMixedElementTypes). An integer or a bool is an element type like any other: a number
/// becoming one is a conversion the program writes, so a mask is written `where(mask, x, 0.0)` or
/// `f32(mask)`.
///
/// The two operands the rule reads are named by index: an operator's operands are not always its
/// first two, and `where` reads its condition first and the two values it chooses between after
/// it.
std::optional<TypeCode>
operandType(const InferContext &ctx, size_t lhsIndex, size_t rhsIndex) {
    const TensorFacts lhs = ctx.facts(lhsIndex), rhs = ctx.facts(rhsIndex);
    if (isTensorArg(ctx, lhsIndex) == isTensorArg(ctx, rhsIndex)) {
        refuseMixedElementTypes(lhs.dtype, rhs.dtype);
        return commonElementType(lhs.dtype, rhs.dtype);
    }
    const bool tensorFirst = isTensorArg(ctx, lhsIndex);
    const size_t scalarIndex = tensorFirst ? rhsIndex : lhsIndex;
    const TensorFacts &tensor = tensorFirst ? lhs : rhs;
    Type *scalar = ctx.type(scalarIndex);
    if (!tensor.dtype || scalar == nullptr) {
        return std::nullopt;
    }
    if (scalar->code() == *tensor.dtype) {
        return tensor.dtype;
    }
    const TypeCode computed = computedElementType(*tensor.dtype, scalar->code());
    if (!ctx.sourceLevel() || isConstantScalar(ctx, scalarIndex)) {
        return computed;
    }
    // A refusal names the writing that fits either intent: the operand is converted to the
    // element type, and a scalar the program meant to read out of the array is reduced to one. The
    // second spelling is what a `for` round of an open-rank array needs -- the round is the array
    // itself and not its element, so the conversion of the scalar operand alone would leave the
    // program the author meant to write without a way to say it.
    throw std::invalid_argument(
        "the scalar operand has type '" + scalar->toString() + "', but the tensor's element "
        "type is '" +
        typeCodeToString(*tensor.dtype) +
        "': a tensor operator computes in its element type, and there "
        "is no implicit conversion between numeric types (write the conversion, " +
        typeCodeToString(computed) +
        "(value); a scalar read out of the array is written sum(v) or an explicit conversion)");
}

InferFn binaryInfer(bool producesFloat) {
    return [producesFloat](const InferContext &ctx) -> std::optional<Type *> {
        if (!anyTensor(ctx, 2)) {
            return std::nullopt;
        }
        const TensorFacts lhs = ctx.facts(0), rhs = ctx.facts(1);
        std::optional<TypeCode> dtype = operandType(ctx, 0, 1);
        if (producesFloat && dtype && !isReducedFloatTensorType(*dtype)) {
            // Div and Pow produce a float: f64 when a tensor operand is f64, f32 otherwise. A
            // bf16 or f16 operand keeps its element type: the quotient is computed in f32 and
            // rounded once when it is stored (the one arithmetic path of dtype.h).
            dtype = *dtype == TypeCode::Float64 ? std::optional(TypeCode::Float64)
                                                : std::optional(TypeCode::Float32);
        }
        return tensorOf(dtype, broadcast(lhs.shape, rhs.shape));
    };
}

/// A comparison of two numeric arrays compares elements of one element type: the two operands are
/// read by the same rule as the arithmetic around them (`operandType`), so an f64 array beside an
/// f32 one is refused (refuseMixedElementTypes) rather than compared element by element at a width
/// the program did not write, and a scalar operand - a literal above all - is read at the tensor's
/// element type. The element type that rule answers with is not the comparison's: the result is a
/// `bool` array of the broadcast shape.
std::optional<Type *> compareInfer(const InferContext &ctx) {
    if (!anyTensorLike(ctx, 2)) {
        return std::nullopt;
    }
    const TensorFacts lhs = ctx.facts(0), rhs = ctx.facts(1);
    operandType(ctx, 0, 1);
    return tensorOf(TypeCode::Bool, broadcast(lhs.shape, rhs.shape));
}

InferFn unaryInfer(bool producesFloat) {
    return [producesFloat](const InferContext &ctx) -> std::optional<Type *> {
        const TensorFacts in = ctx.facts(0);
        std::optional<TypeCode> dtype = in.dtype;
        if (producesFloat && in.dtype && !isReducedFloatTensorType(*in.dtype)) {
            // A math function keeps f64: f64 in, f64 out. An f32 or integer input gives f32,
            // the type these operators have always produced. A bf16 or f16 input keeps its
            // element type and is rounded once when it is stored (dtype.h).
            dtype = *in.dtype == TypeCode::Float64 ? std::optional(TypeCode::Float64)
                                                   : std::optional(TypeCode::Float32);
        }
        return tensorOf(dtype, in.shape);
    };
}

const std::vector<ParamSpec> kBinaryParams = {
    {"lhs", ParamKind::TensorOrScalar},
    {"rhs", ParamKind::TensorOrScalar},
};
const std::vector<ParamSpec> kCompareParams = {
    {"lhs", ParamKind::TensorLikeOrScalar},
    {"rhs", ParamKind::TensorLikeOrScalar},
};
const std::vector<ParamSpec> kUnaryParams = {{"t", ParamKind::Tensor}};
/// `!x` takes a mask, and a mask is its own category: a bool array is not a numeric array, so the
/// signature an error quotes reads `bool[]` (`op_def.cpp`, `kindText`) rather than `float[..]`.
const std::vector<ParamSpec> kNotParams = {{"t", ParamKind::BoolArray}};

OpTraits elementwiseTraits() { return OpTraits{.pure = true, .elementwise = true}; }

template <k::BinaryOp Op>
OpDef binaryDef(std::string_view name, std::vector<std::string_view> exports) {
    return OpDef{
        .name      = name,
        .exports   = std::move(exports),
        .params    = kBinaryParams,
        .resultDoc = "float[...]",
        .infer     = binaryInfer(k::binaryProducesFloat(Op)),
        .kernel    = &binaryKernel<Op>,
        .traits    = elementwiseTraits(),
        .cost      = &elementwiseCost,
    };
}

template <k::CompareOp Op>
OpDef compareDef(std::string_view name, std::vector<std::string_view> exports) {
    return OpDef{
        .name      = name,
        .exports   = std::move(exports),
        .params    = kCompareParams,
        .resultDoc = "bool[...]",
        .infer     = compareInfer,
        .kernel    = &compareKernel<Op>,
        .traits    = elementwiseTraits(),
        .cost      = &elementwiseCost,
    };
}

template <k::UnaryOp Op>
OpDef unaryDef(std::string_view name, std::vector<std::string_view> exports) {
    return OpDef{
        .name    = name,
        .exports = std::move(exports),
        .params  = kUnaryParams,
        // What the operator gives back, in the words of the same predicate the inference uses:
        // `neg`, `abs` and `relu` keep the element type of their argument, every other map
        // computes a float from it. The record said `float[...]` for all of them, which is the
        // wrong answer for those three whenever the argument is not a float array.
        .resultDoc = k::unaryProducesFloat(Op) ? "float[...]" : "T[...]",
        .infer     = unaryInfer(k::unaryProducesFloat(Op)),
        .kernel    = &unaryKernel<Op>,
        .traits    = elementwiseTraits(),
        .cost      = &elementwiseCost,
    };
}

/// `!` is the logical negation: an array of bools is the only array it takes. A numeric array is
/// refused here rather than negated silently -- `!xs` on `f32[]` would otherwise compute a mask and
/// store it back as zeros and ones, which is neither the type the program wrote nor an answer. The
/// rule is the one the unary `-` follows on the other side: `-xs` is element-wise on a numeric
/// array, and an array of bools has no negation but this one.
std::optional<Type *> notInfer(const InferContext &ctx) {
    const TensorFacts in = ctx.facts(0);
    if (!in.dtype || *in.dtype != TypeCode::Bool) {
        return std::nullopt;
    }
    return tensorOf(in.dtype, in.shape);
}

/// `!x` on a mask: the operand is a bool array (`[true, false]`), which is not a numeric tensor,
/// so the parameter kind is the wider one and the kernel converts it (`tensorArg` with `allowArray`
/// below). It is registered in `__not__` -- the group the language's `!` resolves in -- because
/// `a !== b` on arrays is written `!(a === b)`: the element-wise comparison of the two operands,
/// then the negation of the mask it gives. Without an element-wise `not` that decomposition has no
/// second half, and the `!==` arms are the only way to express it.
OpDef notDef() {
    return OpDef{
        .name      = "not",
        .exports   = {"__not__"},
        .params    = kNotParams,
        .resultDoc = "bool[...]",
        .infer     = notInfer,
        .kernel    = &unaryKernel<k::UnaryOp::Not>,
        .traits    = elementwiseTraits(),
        .cost      = &elementwiseCost,
    };
}

slot_t whereKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("where", [&] {
        k::ScalarOperand lhsScalar{}, rhsScalar{};
        const auto condTensor = tensorArg(norm, 0);
        const k::Operand cond = k::Operand::of(condTensor);
        const auto lhs        = operandArg(norm, 1, lhsScalar);
        const auto rhs        = operandArg(norm, 2, rhsScalar);
        return wrap(norm.resultType(), k::where(cond, lhs, rhs, resultAllocator()));
    });
}

/// The condition selects between the two values and is not one of them: the element type is the
/// one the two values state (argument 1 and 2), and the mask is bool whatever that type is.
std::optional<Type *> whereInfer(const InferContext &ctx) {
    const TensorFacts c = ctx.facts(0), a = ctx.facts(1), b = ctx.facts(2);
    return tensorOf(operandType(ctx, 1, 2), broadcast(c.shape, broadcast(a.shape, b.shape)));
}

// ---------------------------------------------------------------- VJP rules

// Rules of broadcasting binary operators reduce each operand's gradient to its shape; an operand
// that is a float receives the gradient's sum.

void addVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        accumulateOperand(b, call.inputs[0], *dy);
        accumulateOperand(b, call.inputs[1], *dy);
    }
}

void subtractVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        accumulateOperand(b, call.inputs[0], *dy);
        accumulateOperand(b, call.inputs[1], addTensorOper(b, "tensor:neg", {*dy}));
    }
}

void multiplyVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        const vjp_node_t lhs = call.inputs[0], rhs = call.inputs[1];
        accumulateOperand(b, lhs, addTensorOper(b, "tensor:multiply", {*dy, rhs}));
        accumulateOperand(b, rhs, addTensorOper(b, "tensor:multiply", {*dy, lhs}));
    }
}

/// `mul_stated`'s pullback: the product's own, because its value is the product's.
///
/// The two lists are operands the engine does not need: it holds both operands' **values**, which is
/// exactly what the lists stand in for on the library side, where a cotangent's operand is a tangent
/// and a tangent's type states no extents. So the engine's answer and the library's law
/// (`stdlib/rulesets/transpose.cml#mul_stated_t`) are the same four reads and the same two products,
/// and the table comparison `scripts/vjp-parity.mjs` sees a law with a rule behind it.
void mulStatedVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 4, 4);
    if (auto dy = b.gradientOf(call.output)) {
        const vjp_node_t lhs = call.inputs[0], rhs = call.inputs[1];
        accumulateOperand(b, lhs, addTensorOper(b, "tensor:multiply", {*dy, rhs}));
        accumulateOperand(b, rhs, addTensorOper(b, "tensor:multiply", {*dy, lhs}));
    }
}

/// `add_stated`'s pullback: the sum's own, because its value is the sum's.
///
/// Four operands and two of them answered: `ax` and `aw` are the extents the reverse *law* reads
/// (`stdlib/rulesets/transpose.cml#add_stated_t`), and the engine hands them over as operands
/// although it never needs them -- it holds both operands' values, which is exactly what the lists
/// stand in for on the library side, where the position a cotangent is answered for is a tangent
/// and a tangent's type states no extents.
void addStatedVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 4, 4);
    if (auto dy = b.gradientOf(call.output)) {
        accumulateOperand(b, call.inputs[0], *dy);
        accumulateOperand(b, call.inputs[1], *dy);
    }
}

/// `subtract_stated`'s pullback: the difference's own -- `dy` for `x`, `-dy` for `w` -- with the
/// two stated lists read by nothing on this side, for the reason `addStatedVjp` records.
void subtractStatedVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 4, 4);
    if (auto dy = b.gradientOf(call.output)) {
        accumulateOperand(b, call.inputs[0], *dy);
        accumulateOperand(b, call.inputs[1], addTensorOper(b, "tensor:neg", {*dy}));
    }
}

/// `divide`'s pullback and `div_stated`'s: `y = lhs / rhs`, `dlhs = dy / rhs`,
/// `drhs = -dy * y / rhs`.
///
/// One body for the operator and its stated twin, because the twin's value is the quotient and its
/// pullback is therefore the quotient's: `div_stated` carries two more operands (`ax`, `aw`) and the
/// engine reads neither. It holds both operands' **values**, which is what the lists stand in for on
/// the library side, where the operand a cotangent is answered for is a tangent and a tangent's type
/// states no extents (`stdlib/rulesets/transpose.cml#div_stated_t`). The operand count is the only
/// thing that differs between the two rows, and `scripts/vjp-parity.mjs` sees a law behind each.
void dividePullback(VjpBuilder &b, const VjpCall &call, size_t operandCount) {
    requireVjpInputs(call, operandCount, operandCount);
    if (auto dy = b.gradientOf(call.output)) {
        const vjp_node_t lhs = call.inputs[0], rhs = call.inputs[1];
        const vjp_node_t dlhs = addTensorOper(b, "tensor:divide", {*dy, rhs});
        accumulateOperand(b, lhs, dlhs);
        const vjp_node_t scaled = addTensorOper(b, "tensor:multiply", {dlhs, call.output});
        const vjp_node_t neg    = addTensorOper(b, "tensor:neg", {scaled});
        accumulateOperand(b, rhs, neg);
        // The three operators are one chain a backend may run in one pass over the buffers: each
        // element is divided, multiplied and negated in that order, so a backend that keeps the
        // roundings of the operators (7.3) produces the same bits (7.4). The group is recorded
        // where the chain is built; a node another node reads makes the chain unobservable to a
        // backend, which then runs the operators one by one (camel/execute/fusion_group.h).
        //
        // Only when the denominator is differentiated is the chain reachable at all (the neg is
        // what carries the gradient back to `rhs`); otherwise the three nodes are dropped as
        // dead and the attribute would name nodes that are not a group.
        if (b.isActive(rhs)) {
            // The largest group that can run. When the numerator is not differentiated the
            // divide's result has one reader (the multiply), so the three nodes are private and
            // the chain runs as one pass. When it is, the divide's result is also the numerator's
            // gradient: the gradient struct reads it, the chain's head is not private, and the
            // backend declines the three-node group. The multiply and the neg are still private,
            // so the pair is marked instead and runs at the neg off the stored divide's value.
            // One key holds one value per node (camel/core/node_attrs.h): the two groups never
            // share a node, so a node names the group its shape allows.
            if (b.isActive(lhs)) {
                const vjp_node_t pair[] = {scaled, neg};
                b.markFusionGroup(fusionAttrKey(), kMulNegFusion, pair);
            } else {
                const vjp_node_t chain[] = {dlhs, scaled, neg};
                b.markFusionGroup(fusionAttrKey(), kDivideMulNegFusion, chain);
            }
        }
    }
}

void divideVjp(VjpBuilder &b, const VjpCall &call) {
    dividePullback(b, call, 2);
}

/// `div_stated`'s pullback: the quotient's own, for the reason `dividePullback` records. The two
/// extent lists are operands this side never reads.
void divStatedVjp(VjpBuilder &b, const VjpCall &call) {
    dividePullback(b, call, 4);
}

// y = lhs ^ rhs: dlhs = dy * rhs * lhs ^ (rhs - 1), drhs = dy * y * log(lhs).
void powVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        const vjp_node_t lhs = call.inputs[0], rhs = call.inputs[1];
        const vjp_node_t lowered =
            addTensorOper(b, "tensor:subtract", {rhs, floatGradientAtWidth(b, rhs, b.addStaticFloat(1.0))});
        const vjp_node_t slope = addTensorOper(
            b,
            "tensor:multiply",
            {rhs, addTensorOper(b, "tensor:pow", {lhs, lowered})});
        accumulateOperand(b, lhs, addTensorOper(b, "tensor:multiply", {*dy, slope}));
        // The base may be a float: broadcast it to the result before taking its logarithm.
        const vjp_node_t base   = addTensorOper(b, "tensor:broadcast_like", {lhs, call.output});
        const vjp_node_t growth = addTensorOper(
            b,
            "tensor:multiply",
            {call.output, addTensorOper(b, "tensor:log", {base})});
        accumulateOperand(b, rhs, addTensorOper(b, "tensor:multiply", {*dy, growth}));
    }
}

// maximum / minimum: the gradient goes to the selected operand (the left one on ties).
template <bool Max> void extremumVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        const vjp_node_t lhs = call.inputs[0], rhs = call.inputs[1];
        const vjp_node_t left = addTensorOper(b, Max ? "tensor:ge" : "tensor:le", {lhs, rhs});
        const vjp_node_t zero = b.addStaticFloat(0.0);
        accumulateOperand(b, lhs, addTensorOper(b, "tensor:where", {left, *dy, zero}));
        accumulateOperand(b, rhs, addTensorOper(b, "tensor:where", {left, zero, *dy}));
    }
}

/// Unary rules: the input gradient is dy combined with the input and/or output.
template <typename Fn> void unaryRule(VjpBuilder &b, const VjpCall &call, Fn &&gradient) {
    requireVjpInputs(call, 1, 1);
    if (auto dy = b.gradientOf(call.output)) {
        b.accumulateGradient(call.inputs[0], gradient(*dy, call.inputs[0], call.output));
    }
}

void negVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t, vjp_node_t) {
        return addTensorOper(b, "tensor:neg", {dy});
    });
}

void absVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t x, vjp_node_t) {
        const vjp_node_t positive = addTensorOper(b, "tensor:ge", {x, b.addStaticFloat(0.0)});
        return addTensorOper(
            b,
            "tensor:where",
            {positive, dy, addTensorOper(b, "tensor:neg", {dy})});
    });
}

void reluVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t, vjp_node_t y) {
        return reluGradient(b, y, dy);
    });
}

void expVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t, vjp_node_t y) {
        return addTensorOper(b, "tensor:multiply", {dy, y});
    });
}

void logVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t x, vjp_node_t) {
        return addTensorOper(b, "tensor:divide", {dy, x});
    });
}

// y = sqrt(x): dx = dy * 0.5 / y.
void sqrtVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t, vjp_node_t y) {
        const vjp_node_t half = addTensorOper(b, "tensor:multiply", {dy, b.addStaticFloat(0.5)});
        return addTensorOper(b, "tensor:divide", {half, y});
    });
}

// y = x ^ -1/2: dx = -0.5 * dy * y^3.
void rsqrtVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t, vjp_node_t y) {
        const vjp_node_t cube =
            addTensorOper(b, "tensor:multiply", {y, addTensorOper(b, "tensor:multiply", {y, y})});
        const vjp_node_t scaled = addTensorOper(b, "tensor:multiply", {dy, b.addStaticFloat(-0.5)});
        return addTensorOper(b, "tensor:multiply", {scaled, cube});
    });
}

// dy * y * (1 - y)
void sigmoidVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t, vjp_node_t y) {
        const vjp_node_t oneMinusY =
            addTensorOper(b, "tensor:subtract", {b.addStaticFloat(1.0), y});
        const vjp_node_t slope = addTensorOper(b, "tensor:multiply", {y, oneMinusY});
        return addTensorOper(b, "tensor:multiply", {dy, slope});
    });
}

// dy * (1 - y^2)
void tanhVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t, vjp_node_t y) {
        const vjp_node_t ySquared = addTensorOper(b, "tensor:multiply", {y, y});
        const vjp_node_t slope =
            addTensorOper(b, "tensor:subtract", {b.addStaticFloat(1.0), ySquared});
        return addTensorOper(b, "tensor:multiply", {dy, slope});
    });
}

void geluVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t x, vjp_node_t) {
        return addTensorOper(b, "tensor:gelu_grad", {x, dy});
    });
}

void erfVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t x, vjp_node_t) {
        return addTensorOper(b, "tensor:erf_grad", {x, dy});
    });
}

// erfc' = -erf': the gradient of erf with dy negated.
void erfcVjp(VjpBuilder &b, const VjpCall &call) {
    unaryRule(b, call, [&](vjp_node_t dy, vjp_node_t x, vjp_node_t) {
        return addTensorOper(b, "tensor:erf_grad", {x, addTensorOper(b, "tensor:neg", {dy})});
    });
}

// where(cond, lhs, rhs): each branch value receives dy where it was selected.
void whereVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 3, 3);
    if (auto dy = b.gradientOf(call.output)) {
        const vjp_node_t cond = call.inputs[0];
        const vjp_node_t zero = b.addStaticFloat(0.0);
        accumulateOperand(b, call.inputs[1], addTensorOper(b, "tensor:where", {cond, *dy, zero}));
        accumulateOperand(b, call.inputs[2], addTensorOper(b, "tensor:where", {cond, zero, *dy}));
    }
}

/// The two extents lists a **stated binary operator** carries, each compared with the shape of the
/// operand it belongs to: `ax` (operand 2) with the left operand, `aw` (operand 3) with the right.
///
/// The four operators that state a binary's extents -- `mul_stated`, `add_stated`,
/// `subtract_stated`, `div_stated` -- differ in the kernel they run and in nothing else, so the
/// check is written once here and the operator's own name travels into the refusal it reports. A
/// list that disagrees with its operand is a fault and not a silently reshaped answer: the reverse
/// law builds a gradient of that shape, and an extent nobody compared would be a gradient of the
/// wrong shape (`support.h#checkStatedExtents`).
void checkStatedBinaryExtents(ArgsView &norm, std::string_view op) {
    const std::vector<int64_t> ax = intListArg(norm, 2, op);
    const std::vector<int64_t> aw = intListArg(norm, 3, op);
    if (norm.code(0) == TypeCode::Array) {
        checkStatedExtents(tensorMetadataArg(norm, 0), ax, 0, op);
    } else if (!ax.empty()) {
        reportShapeError(
            op, "the left operand is one number, so its stated extents are the empty list");
    }
    if (norm.code(1) == TypeCode::Array) {
        checkStatedExtents(tensorMetadataArg(norm, 1), aw, 0, op);
    } else if (!aw.empty()) {
        reportShapeError(
            op, "the right operand is one number, so its stated extents are the empty list");
    }
}

/// `mul_stated(x, w, ax, aw)`: the product with **both** operands' extents stated beside it.
///
/// The value is `x * w` -- `binaryKernel` is the wrapper `tensor:multiply` runs, so the broadcast, the
/// element type and the one rounding are the definition's own -- and each list is checked against the
/// shape of the operand it belongs to (`support.h#checkStatedExtents`). Nothing at run time reads the
/// lists to compute the value: they are there for the reverse law, which reduces each cotangent to the
/// shape its own operand had and has no value of that operand to read it from
/// (`stdlib/rulesets/transpose.cml#mul_stated_t`, and `stdlib/rulesets/jvp.cml#jvp_mul_tensor` for the
/// half that computes them, where both operands are values).
///
/// One list per operand and not one list, unlike the stated reductions: a product broadcasts, so the
/// two shapes differ (`[2, 2, 3] * [3]`), and one list could not say which shape each cotangent comes
/// back to. An operand that is one number states no extents, and its list is empty.
slot_t mulStatedKernel(ArgsView &with, ArgsView &norm, context::Context &ctx) {
    checkStatedBinaryExtents(norm, "mul_stated");
    return binaryKernel<k::BinaryOp::Mul>(with, norm, ctx);
}

/// `add_stated(x, w, ax, aw)`: the sum with **both** operands' extents stated beside it.
///
/// The value is `x + w` -- `binaryKernel` is the wrapper `tensor:add` runs, so the broadcast, the
/// element type and the one rounding are the definition's own -- and each list is checked against the
/// shape of the operand it belongs to, exactly as `mul_stated`'s are. Nothing at run time reads the
/// lists to compute the value: they are there for the reverse law, which reduces each cotangent to the
/// shape its own operand had (`stdlib/rulesets/transpose.cml#add_stated_t`), and on the reverse side
/// the position a cotangent is answered for is a **tangent** -- a `float[...]`, which states no
/// extents (design principles 5.4) -- so the shape has to come from a known operand. The forward half
/// that computes the two lists is `stdlib/rulesets/jvp.cml#jvp_add_tensor`, where both operands are
/// values and `shape` of each is a value of the half that has one.
///
/// One list per operand and not one list, unlike the stated reductions: a sum broadcasts, so
/// `[2, 2, 3] + [3]` has two different operand shapes and each cotangent comes back to its own. An
/// operand that is one number states no extents, and its list is empty.
slot_t addStatedKernel(ArgsView &with, ArgsView &norm, context::Context &ctx) {
    checkStatedBinaryExtents(norm, "add_stated");
    return binaryKernel<k::BinaryOp::Add>(with, norm, ctx);
}

/// `subtract_stated(x, w, ax, aw)`: the difference with **both** operands' extents stated beside it.
///
/// The value is `x - w` through `tensor:subtract`'s own wrapper, and the two lists are read by
/// `stdlib/rulesets/transpose.cml#subtract_stated_t` for the reason `addStatedKernel` records: the
/// cotangent of a tangent cannot be reduced to a shape the tangent's type does not state.
slot_t subtractStatedKernel(ArgsView &with, ArgsView &norm, context::Context &ctx) {
    checkStatedBinaryExtents(norm, "subtract_stated");
    return binaryKernel<k::BinaryOp::Sub>(with, norm, ctx);
}

/// `div_stated(x, w, ax, aw)`: the quotient with **both** operands' extents stated beside it.
///
/// The value is `x / w` -- `binaryKernel` is the wrapper `tensor:divide` runs, so the broadcast, the
/// element type and the one rounding are the definition's own -- and each list is checked against
/// the shape of the operand it belongs to, exactly as `mul_stated`'s are. Nothing at run time reads
/// the lists to compute the value: they are there for the reverse law, which reduces each cotangent
/// to the shape its own operand had and has no value of that operand to read it from
/// (`stdlib/rulesets/transpose.cml#div_stated_t`, and `stdlib/rulesets/jvp.cml#jvp_divide` for the
/// half that computes them, where both operands are values).
///
/// One list per operand and not one list, for the reason `mul_stated` records: a quotient broadcasts
/// as a product does, so the operands' shapes differ and each cotangent comes back to its **own**.
/// An operand that is one number states no extents, and its list is empty.
slot_t divStatedKernel(ArgsView &with, ArgsView &norm, context::Context &ctx) {
    checkStatedBinaryExtents(norm, "div_stated");
    return binaryKernel<k::BinaryOp::Div>(with, norm, ctx);
}

} // namespace

std::vector<OpDef> elementwiseOps() {
    std::vector<OpDef> defs;
    defs.push_back(binaryDef<k::BinaryOp::Add>("add", {"__add__"}));
    defs.push_back(binaryDef<k::BinaryOp::Sub>("subtract", {"__sub__"}));
    defs.push_back(binaryDef<k::BinaryOp::Mul>("multiply", {"__mul__"}));
    // The stated twin of the product above: the same value, with the two operands' extents as two
    // more operands (`mulStatedKernel`). Its signature is declared in `stdlib/tensor.cml`, because
    // the shape of a product is the broadcast of two shapes and a declaration is the only place that
    // says so without a value.
    defs.push_back(
        OpDef{
            .name    = "mul_stated",
            .exports = {"mul_stated"},
            .params =
                {{"x", ParamKind::TensorOrScalar},
                 {"w", ParamKind::TensorOrScalar},
                 {"ax", ParamKind::IntArray},
                 {"aw", ParamKind::IntArray}},
            .resultDoc = "float[...]",
            .infer     = binaryInfer(k::binaryProducesFloat(k::BinaryOp::Mul)),
            .kernel    = &mulStatedKernel,
            .traits    = {},
            .cost      = &elementwiseCost});
    // The stated twins of the sum and the difference, one step simpler than the product's above:
    // the same value, with the two operands' extents as two more operands (`addStatedKernel`,
    // `subtractStatedKernel`). Their signatures are declared in `stdlib/tensor.cml` for the same
    // reason: a sum's shape is the broadcast of two shapes, and a declaration is the only place
    // that says so without a value.
    defs.push_back(
        OpDef{
            .name    = "add_stated",
            .exports = {"add_stated"},
            .params =
                {{"x", ParamKind::TensorOrScalar},
                 {"w", ParamKind::TensorOrScalar},
                 {"ax", ParamKind::IntArray},
                 {"aw", ParamKind::IntArray}},
            .resultDoc = "float[...]",
            .infer     = binaryInfer(k::binaryProducesFloat(k::BinaryOp::Add)),
            .kernel    = &addStatedKernel,
            .traits    = {},
            .cost      = &elementwiseCost});
    defs.push_back(
        OpDef{
            .name    = "subtract_stated",
            .exports = {"subtract_stated"},
            .params =
                {{"x", ParamKind::TensorOrScalar},
                 {"w", ParamKind::TensorOrScalar},
                 {"ax", ParamKind::IntArray},
                 {"aw", ParamKind::IntArray}},
            .resultDoc = "float[...]",
            .infer     = binaryInfer(k::binaryProducesFloat(k::BinaryOp::Sub)),
            .kernel    = &subtractStatedKernel,
            .traits    = {},
            .cost      = &elementwiseCost});
    // The stated twin of the quotient, the fourth of the family above: the same value, with the two
    // operands' extents as two more operands (`divStatedKernel`). Its signature is declared in
    // `stdlib/tensor.cml` for the same reason theirs are: a quotient's shape is the broadcast of two
    // shapes, and a declaration is the only place that says so without a value. It exists because
    // three forward rules write a division in their linear half (`jvp_sqrt`, `jvp_log`, `jvp_divide`)
    // and the divisor and the dividend are tangents on the reverse side.
    defs.push_back(
        OpDef{
            .name    = "div_stated",
            .exports = {"div_stated"},
            .params =
                {{"x", ParamKind::TensorOrScalar},
                 {"w", ParamKind::TensorOrScalar},
                 {"ax", ParamKind::IntArray},
                 {"aw", ParamKind::IntArray}},
            .resultDoc = "float[...]",
            .infer     = binaryInfer(k::binaryProducesFloat(k::BinaryOp::Div)),
            .kernel    = &divStatedKernel,
            .traits    = {},
            .cost      = &elementwiseCost});
    defs.push_back(binaryDef<k::BinaryOp::Div>("divide", {"__div__"}));
    defs.push_back(binaryDef<k::BinaryOp::Pow>("pow", {"__pow__"}));
    defs.push_back(binaryDef<k::BinaryOp::Max>("maximum", {"maximum"}));
    defs.push_back(binaryDef<k::BinaryOp::Min>("minimum", {"minimum"}));
    // `%` over numeric arrays. It is the element type's own operator, applied elementwise: a
    // bf16 or f16 array computes in f32 and rounds once, the same path as + - * / and pow, so
    // reduced precision is not a reason to refuse it (design principles 7.3). Two scalars never
    // reach this definition (binaryInfer), so the scalar `%` is unchanged.
    defs.push_back(binaryDef<k::BinaryOp::Mod>("mod", {"__mod__"}));

    defs.push_back(compareDef<k::CompareOp::Less>("lt", {"__lt__"}));
    defs.push_back(compareDef<k::CompareOp::LessEqual>("le", {"__le__"}));
    defs.push_back(compareDef<k::CompareOp::Greater>("gt", {"__gt__"}));
    defs.push_back(compareDef<k::CompareOp::GreaterEqual>("ge", {"__ge__"}));
    // Equality and inequality of two arrays are elementwise (`===`, `!==`, design principles
    // 4.2). The whole comparison is `==` and belongs to the core's operator, which reduces this
    // one; there is no library operator named `eq` or `ne` beside them.
    defs.push_back(compareDef<k::CompareOp::Equal>("strict_eq", {"__strict_eq__"}));
    defs.push_back(compareDef<k::CompareOp::NotEqual>("strict_neq", {"__strict_neq__"}));

    defs.push_back(unaryDef<k::UnaryOp::Neg>("neg", {"__neg__"}));
    defs.push_back(unaryDef<k::UnaryOp::Abs>("abs", {"abs"}));
    defs.push_back(unaryDef<k::UnaryOp::Exp>("exp", {"exp"}));
    defs.push_back(unaryDef<k::UnaryOp::Log>("log", {"log"}));
    defs.push_back(unaryDef<k::UnaryOp::Sqrt>("sqrt", {"sqrt"}));
    defs.push_back(unaryDef<k::UnaryOp::Rsqrt>("rsqrt", {"rsqrt"}));
    defs.push_back(unaryDef<k::UnaryOp::Sigmoid>("sigmoid", {"sigmoid"}));
    defs.push_back(unaryDef<k::UnaryOp::Tanh>("tanh", {"tanh"}));
    defs.push_back(unaryDef<k::UnaryOp::Relu>("relu", {"relu"}));
    defs.push_back(unaryDef<k::UnaryOp::Gelu>("gelu", {"gelu"}));
    defs.push_back(unaryDef<k::UnaryOp::Erf>("erf", {"erf"}));
    defs.push_back(unaryDef<k::UnaryOp::Erfc>("erfc", {"erfc"}));
    // `!` on a mask, in the core's `__not__` group: the second half of `a !== b` on arrays.
    defs.push_back(notDef());

    defs.push_back(
        OpDef{
            .name    = "where",
            .exports = {"where"},
            .params =
                {{"cond", ParamKind::Tensor},
                 {"lhs", ParamKind::TensorOrScalar},
                 {"rhs", ParamKind::TensorOrScalar}},
            .resultDoc = "float[...]",
            .infer     = whereInfer,
            .kernel    = &whereKernel,
            .traits    = elementwiseTraits(),
            .cost      = &elementwiseCost,
        });
    setVjp(defs, "add", &addVjp);
    setVjp(defs, "subtract", &subtractVjp);
    setVjp(defs, "multiply", &multiplyVjp);
    setVjp(defs, "mul_stated", &mulStatedVjp);
    setVjp(defs, "add_stated", &addStatedVjp);
    setVjp(defs, "subtract_stated", &subtractStatedVjp);
    setVjp(defs, "div_stated", &divStatedVjp);
    setVjp(defs, "divide", &divideVjp);
    setVjp(defs, "pow", &powVjp);
    setVjp(defs, "maximum", &extremumVjp<true>);
    setVjp(defs, "minimum", &extremumVjp<false>);
    setVjp(defs, "neg", &negVjp);
    setVjp(defs, "abs", &absVjp);
    setVjp(defs, "exp", &expVjp);
    setVjp(defs, "log", &logVjp);
    setVjp(defs, "sqrt", &sqrtVjp);
    setVjp(defs, "rsqrt", &rsqrtVjp);
    setVjp(defs, "sigmoid", &sigmoidVjp);
    setVjp(defs, "tanh", &tanhVjp);
    setVjp(defs, "relu", &reluVjp);
    setVjp(defs, "gelu", &geluVjp);
    setVjp(defs, "erf", &erfVjp);
    setVjp(defs, "erfc", &erfcVjp);
    setVjp(defs, "where", &whereVjp);
    // Comparisons are locally constant.
    for (std::string_view name : {"lt", "le", "gt", "ge", "strict_eq", "strict_neq"}) {
        setVjp(defs, name, &camel::core::noGradient);
    }
    return defs;
}

} // namespace camel::tensor::ops
