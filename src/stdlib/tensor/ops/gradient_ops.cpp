// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Operators serving differentiation: the gradient-shaped counterparts of
 * forward operators that derivative rules emit, the tangent space of tensors,
 * and a few shape queries that are useful on their own (zeros_like,
 * ones_like, numel, dim).
 *
 * The internal operators have no source-level name; rules refer to them by
 * URI.
 */

#include "../attrs.h"
#include "../kernels/elementwise.h"
#include "../kernels/gradient.h"
#include "../kernels/layout.h"
#include "../kernels/normalization.h"
#include "../type.h"
#include "camel/core/derivative.h"
#include "camel/core/error/runtime.h"
#include "camel/core/rtdata/axis.h"
#include "catalog.h"
#include "cost.h"
#include "support.h"
#include <format>

namespace camel::tensor::ops {

using namespace camel::core::type;
namespace k = camel::tensor::kernels;

namespace {

TensorArg likeArg(ArgsView &norm, size_t index) { return tensorMetadataArg(norm, index); }

slot_t zerosLikeKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("zeros_like", [&] {
        const auto t = tensorMetadataArg(norm, 0);
        return wrap(norm.resultType(), k::full(t->dtype(), t->shapeSpan(), 0.0, resultAllocator()));
    });
}

slot_t onesLikeKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("ones_like", [&] {
        const auto t = tensorMetadataArg(norm, 0);
        return wrap(norm.resultType(), k::full(t->dtype(), t->shapeSpan(), 1.0, resultAllocator()));
    });
}

slot_t numelKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return camel::core::rtdata::toSlot(
        static_cast<int64_t>(tensorMetadataArg(norm, 0, true)->numel()));
}

slot_t dimKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("dim", [&] {
        const auto t = tensorMetadataArg(norm, 0, true);
        // An axis is a position counted from 0 (`rtdata/axis.h`), so a negative one is refused and
        // a caller that means the last dimension writes `rank - 1`.
        const size_t axis = camel::core::rtdata::requireAxis(
            intArg(norm, 1),
            t->rank(),
            [&](const std::string &why) {
                camel::core::error::throwRuntimeFault(
                    camel::core::error::RuntimeDiag::InvalidArgument,
                    "tensor:dim",
                    why);
            },
            camel::core::rtdata::axisInputShape(t->shapeSpan()));
        return camel::core::rtdata::toSlot(static_cast<int64_t>(t->dim(axis)));
    });
}

slot_t sumToKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("sum_to", [&] {
        const Shape at = shapeArg(norm, 1);
        return wrap(norm.resultType(), k::sumTo(tensorArg(norm, 0), at, resultAllocator()));
    });
}

/// `sum_to_stated(t, at, extents)`: `sum_to(t, at)` with the extents of `t` stated beside the
/// target. A reduction forgets how long the axes it added up were, and its adjoint spreads the
/// cotangent back over them, so the reverse law reads `extents` instead of `t`
/// (`rulesets.transpose`'s `sum_to_stated_t`). The list is checked against the tensor, so a spread
/// over extents nobody verified is a fault and not a gradient of the wrong shape.
slot_t sumToStatedKernel(ArgsView &with, ArgsView &norm, context::Context &ctx) {
    checkStatedExtents(
        tensorMetadataArg(norm, 0),
        intListArg(norm, 2, "sum_to_stated"),
        0,
        "sum_to_stated");
    return sumToKernel(with, norm, ctx);
}

slot_t broadcastLikeKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("broadcast_like", [&] {
        const auto like = likeArg(norm, 1);
        // A scalar is spread at the element type of the value it is made like: the result is that
        // value's gradient, and it is read at the width that value's type names. Filling at any
        // other width puts a number of one width behind a type of another -- an f32 1.0 read as
        // f64 is 0.0078125, and a row of them is not the adjoint.
        const TypeCode dtype = like->dtype();
        if (norm.type(0)->code() == TypeCode::Float64 || norm.type(0)->code() == TypeCode::Float32) {
            return wrap(
                norm.resultType(),
                k::fill(numberArg(norm, 0), dtype, like->shapeSpan(), resultAllocator()));
        }
        return wrap(
            norm.resultType(),
            k::broadcastTo(tensorArg(norm, 0), like->shapeSpan(), resultAllocator()));
    });
}

slot_t expandAxisKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("expand_axis", [&] {
        return wrap(norm.resultType(), k::expandAxis(
            tensorArg(norm, 0),
            likeArg(norm, 1)->shapeSpan(),
            intArg(norm, 2),
            hasArg(norm, 3) && boolArg(norm, 3),
            resultAllocator()));
    });
}

slot_t geluGradKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("gelu_grad", [&] {
        return wrap(
            norm.resultType(),
            k::geluGrad(tensorArg(norm, 0), tensorArg(norm, 1), resultAllocator()));
    });
}

slot_t erfGradKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("erf_grad", [&] {
        return wrap(
            norm.resultType(),
            k::erfGrad(tensorArg(norm, 0), tensorArg(norm, 1), resultAllocator()));
    });
}

// layer_norm_grad(x, gamma, dy, which, eps?): which 0 = input, 1 = gamma, 2 = beta.
slot_t layerNormGradKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("layer_norm_grad", [&] {
        const int64_t which = intArg(norm, 3);
        if (which < 0 || which > 2) {
            throw std::invalid_argument("layer_norm_grad: unknown gradient selector");
        }
        return wrap(
            norm.resultType(),
            k::layerNormGrad(
                tensorArg(norm, 0),
                tensorArg(norm, 1),
                tensorArg(norm, 2),
                hasArg(norm, 4) ? numberArg(norm, 4) : k::kLayerNormEpsilon,
                static_cast<k::LayerNormGrad>(which),
                resultAllocator()));
    });
}

template <bool Lhs> slot_t matmulGradKernel(ArgsView &, ArgsView &norm, context::Context &) {
    const bool useLibrary = usesLibraryGemm(norm.attrs());
    return runKernel(Lhs ? "matmul_grad_lhs" : "matmul_grad_rhs", [&] {
        const auto dy  = tensorArg(norm, 0);
        const auto lhs = tensorArg(norm, 1);
        const auto rhs = tensorArg(norm, 2);
        return wrap(norm.resultType(),
            Lhs ? k::matmulGradLhs(dy, lhs, rhs, useLibrary, resultAllocator())
                : k::matmulGradRhs(dy, lhs, rhs, useLibrary, resultAllocator()));
    });
}

slot_t castLikeKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("cast_like", [&] {
        auto g    = tensorMetadataArg(norm, 0);
        auto like = likeArg(norm, 1);
        if (g->dtype() != like->dtype()) {
            g->requireHostElements(norm.oper());
            // `cast` makes the answer; the returned owner becomes the result's count.
            return wrap(norm.resultType(), k::cast(g.get(), like->dtype(), resultAllocator()));
        }
        // Answering the operand as the result: a tensor converted for this call is handed over,
        // the tensor the normalizer lent us is shared. Neither takes the operand's own count.
        return wrap(norm.resultType(), g.handOver());
    });
}

slot_t permuteInverseKernel(ArgsView &, ArgsView &norm, context::Context &) {
    return runKernel("permute_inverse", [&] {
        const Shape perm = shapeArg(norm, 1);
        Shape inverse(perm.size(), 0);
        for (size_t i = 0; i < perm.size(); ++i) {
            const int64_t p = perm[i] < 0 ? perm[i] + static_cast<int64_t>(perm.size()) : perm[i];
            if (p < 0 || p >= static_cast<int64_t>(perm.size())) {
                throw std::invalid_argument("permute_inverse: axis out of range");
            }
            inverse[static_cast<size_t>(p)] = static_cast<int64_t>(i);
        }
        return wrap(norm.resultType(), k::permute(tensorArg(norm, 0), inverse, resultAllocator()));
    });
}

// ---------------------------------------------------------------- inference

std::optional<Type *> sameAsFirst(const InferContext &ctx) { return tensorOf(ctx.facts(0)); }

std::optional<Type *> intScalar(const InferContext &) { return Type::Int64(); }

/// `sum_to(t, at)`: `t` reduced over its leading axes to the extents `at` states. The extents are
/// the target itself and nothing else is read for them -- not another tensor's shape and not the
/// type: the length is the caller's (the extents are the primal's runtime
/// shape, and no type states them).
std::optional<Type *> sumToInfer(const InferContext &ctx) {
    const auto dtype = ctx.facts(0).dtype;
    // The result's **extents** are the target list's values, and when that list is a constant they
    // are facts of this call: nothing reads the primal's shape, the numbers are the ones the call
    // carries (`reshape<[2, 3]>` states its result the same way). They have to be said, because a
    // back end that emits a strided kernel needs every extent --
    // `modules/tiles/src/compiler.cpp#lower` refuses an operator "needs a statically known f32
    // tensor result" otherwise, which is how a rank without extents stopped every device compile of
    // a pullback (`tiles.mean_grad.source.*` and its family).
    if (const auto at = ctx.constInts(1)) {
        tensor::StaticShape shape;
        shape.reserve(at->size());
        for (const int64_t extent : *at) {
            shape.emplace_back(extent);
        }
        return tensorOf(dtype, shape);
    }
    // When the list is a **value** the model computes -- a dynamic-batch `shape(y)` -- only its
    // length is a fact (an `int64[n]` argument states it: a list written in place, or a
    // `tensor:shape` node whose operand's rank is fixed). Then only the rank is stated: the extents
    // stay in the list, where they are, and the exporter reads the rank it needs.
    const auto length = ctx.facts(1).shape;
    if (!length || length->size() != 1 || !(*length)[0]) {
        return tensorOf(dtype, std::nullopt);
    }
    return tensorOf(dtype, PartialInts(static_cast<size_t>(*(*length)[0])));
}

/// The signature of `sum_to`, `broadcast_like`, `expand_axis`, `gelu_grad`, `erf_grad` and the
/// two matmul gradients: `::<T>(g: T[..], like: T[..])`. The result is
/// argument `index`'s shape and element type, and the other argument is that same element type. A
/// gradient is read at the width of the value it is the gradient of (design principles 12.1): an
/// f32 fill read as f64 is 0.0078125, not the derivative.
///
/// Two operands whose element types differ match no arm -- there is no conversion between numeric
/// types to reach one (design principles 7.1) -- so the call is refused by the signature, not
/// narrowed into an arm. The element type is the one the type carries, so it is read whatever is
/// known about the shapes: an operand whose extents no fact pins down still has its own element
/// type, and an f64 array of unknown shape beside an f32 one is as mixed as a known one. Only a
/// *literal* takes its element type from the context it is written in, and that is the caller's
/// rule, not an allowance of this operator: a value that carries an element type of its own -- a
/// variable, a parameter, a tensor of another width -- is that type, and a rule that needs a
/// constant writes it at the element type of the value it is made like.
InferFn gradientLikeTyped(size_t index) {
    return [index](const InferContext &ctx) -> std::optional<Type *> {
        const auto &like  = ctx.facts(index);
        const auto &other = ctx.facts(index == 0 ? 1 : 0);
        if (like.dtype && other.dtype && *like.dtype != *other.dtype) {
            return std::nullopt;
        }
        return tensorOf(like.dtype, like.shape);
    };
}

/// layer_norm_grad(x, gamma, dy, which, eps?): the answer is written at the input's element type --
/// `layerNormGradArm<Code>` is chosen by `x`'s dtype and writes all three answers at it (design
/// principles 12.1: a gradient is the width of the value it belongs to). This stated `f32` whatever
/// the input was, which is not what the kernel does: for an `f64` input the two statements
/// disagree, and this is the half that was wrong. Aligning it moves no value -- an `f64` model's
/// gradient already read as `f64` through the VJP that emits this operator (`to_bytes` 48 bytes for
/// an `f64` [2, 3], and the derivative's own numbers, measured before and after this line) -- so
/// what changes is the answer to "what does this operator produce", not an answer anybody read. The
/// kernels whose storage and declared width really did disagree are `#geluGrad` and `#erfGrad`.
std::optional<Type *> layerNormGradInfer(const InferContext &ctx) {
    const auto which = ctx.constInt(3);
    const auto dtype = ctx.facts(0).dtype;
    const std::optional<TypeCode> code =
        dtype && *dtype == TypeCode::Float64 ? TypeCode::Float64 : TypeCode::Float32;
    if (!which) {
        return tensorOf(code, std::nullopt);
    }
    return tensorOf(code, ctx.facts(*which == 0 ? 0 : 1).shape);
}

std::optional<Type *> castLikeInfer(const InferContext &ctx) {
    return tensorOf(ctx.facts(1).dtype, ctx.facts(0).shape);
}

/// permute_inverse(g, perm): g's axes put back where `perm` took them from.
std::optional<Type *> permuteInverseInfer(const InferContext &ctx) {
    const auto shape = ctx.facts(0).shape;
    const auto perm  = ctx.constInts(1);
    if (!shape || !perm || perm->size() != shape->size()) {
        return tensorOf(TypeCode::Float32, std::nullopt);
    }
    StaticShape result(shape->size(), std::nullopt);
    const auto rank = static_cast<int64_t>(perm->size());
    for (size_t i = 0; i < perm->size(); ++i) {
        const int64_t p = (*perm)[i] < 0 ? (*perm)[i] + rank : (*perm)[i];
        if (p < 0 || p >= rank) {
            return tensorOf(TypeCode::Float32, std::nullopt);
        }
        result[static_cast<size_t>(p)] = (*shape)[i];
    }
    return tensorOf(TypeCode::Float32, result);
}

OpDef internal(
    std::string_view name, std::vector<ParamSpec> params, InferFn infer, operator_t kernel,
    camel::ops::CostFormula cost = {}) {
    return OpDef{
        .name      = name,
        .exports   = {},
        .params    = std::move(params),
        .resultDoc = "float[...]",
        .infer     = std::move(infer),
        .kernel    = kernel,
        .traits    = {},
        .cost      = std::move(cost)};
}

// ---------------------------------------------------------------- tangent space

/// An integer or boolean tensor is discrete: its derivative is zero by definition (design
/// principles 12.1). It has no tangent space, but a value computed from a parameter and held in
/// one -- an argmax result, a comparison mask -- neither loses a gradient nor must be refused
/// when it is converted back to float: the derivative there is zero.
bool tensorIsDiscrete(const type::Type *type) {
    if (!isTensorType(type)) {
        return false;
    }
    const auto dtype = tensorFactsOf(type).dtype;
    return dtype && (*dtype == TypeCode::Int32 || *dtype == TypeCode::Int64 ||
                     *dtype == TypeCode::Bool);
}

// ---------------------------------------------------------------- VJP rules
// The gradient operators are differentiable too, so a gradient can be differentiated again.

/// sum_to(t, at) reduces the leading axes; its gradient broadcasts back to `t`'s shape.
void sumToVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        b.accumulateGradient(
            call.inputs[0],
            addTensorOperFor(b, call.inputs[0], "tensor:broadcast_like", {*dy, call.inputs[0]}));
    }
}

/// sum_to_stated(t, at, extents) is sum_to and its gradient is the same spread to `t`'s shape.
void sumToStatedVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 3, 3);
    if (auto dy = b.gradientOf(call.output)) {
        b.accumulateGradient(
            call.inputs[0],
            addTensorOperFor(b, call.inputs[0], "tensor:broadcast_like", {*dy, call.inputs[0]}));
    }
}

/// broadcast_like(g, like) spreads g; its gradient sums back to g's shape (a number for a number).
void broadcastLikeVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        const vjp_node_t g = call.inputs[0];
        if (isTensorNode(b, g)) {
            // The reduction's target is the extents, not the value: `sum_to` takes an `int[]`, so the shape is computed as an operand of its own.
            const vjp_node_t shape = b.addOper(
                shapeListType(b, g),
                "tensor:shape",
                std::span<const vjp_node_t>(&g, 1));
            b.accumulateGradient(g, addTensorOperFor(b, g, "tensor:sum_to", {*dy, shape}));
        } else if (isFloatNode(b, g)) {
            // The reduction is declared at the width the cotangent already has: `sum` answers f32
            // from f32 (its f64 accumulator is `sum_f32`'s own rule, not a wider tensor), so an f32
            // value's gradient stays f32. Declaring it float64 here widened the tensor, summed at
            // f64 and narrowed back -- see `sumAcrossWidth` in vjp.cpp.
            b.accumulateGradient(g, sumAcrossWidth(b, *dy));
        }
    }
}

/// expand_axis(g, like, axis, keepdims) spreads g over an axis; its gradient sums over it.
void expandAxisVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 3, 4);
    if (auto dy = b.gradientOf(call.output)) {
        const vjp_node_t keepDims = call.inputs.size() > 3 ? call.inputs[3] : staticBool(b, true);
        b.accumulateGradient(
            call.inputs[0],
            addTensorOperFor(
                b,
                call.inputs[0],
                "tensor:sum_axis",
                {*dy, call.inputs[2], keepDims}));
    }
}

void castLikeVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        b.accumulateGradient(
            call.inputs[0],
            addTensorOperFor(b, call.inputs[0], "tensor:cast_like", {*dy, call.inputs[0]}));
    }
}

void permuteInverseVjp(VjpBuilder &b, const VjpCall &call) {
    requireVjpInputs(call, 2, 2);
    if (auto dy = b.gradientOf(call.output)) {
        b.accumulateGradient(
            call.inputs[0],
            addTensorOperFor(b, call.inputs[0], "tensor:permute", {*dy, call.inputs[1]}));
    }
}

} // namespace

std::vector<OpDef> gradientOps() {
    std::vector<OpDef> defs;
    defs.push_back(
        OpDef{
            .name      = "zeros_like",
            .exports   = {"zeros_like"},
            .params    = {{"t", ParamKind::Tensor}},
            .resultDoc = "T[...]",
            .infer     = sameAsFirst,
            .kernel    = &zerosLikeKernel,
            .traits    = {}});
    defs.push_back(
        OpDef{
            .name      = "ones_like",
            .exports   = {"ones_like"},
            .params    = {{"t", ParamKind::Tensor}},
            .resultDoc = "T[...]",
            .infer     = sameAsFirst,
            .kernel    = &onesLikeKernel,
            .traits    = {}});
    defs.push_back(OpDef{
        .name          = "numel",
        .exports       = {"numel"},
        .params        = {{"t", ParamKind::TensorLike}},
        .resultDoc     = "int",
        .infer         = intScalar,
        .kernel        = &numelKernel,
        .traits        = {},
        .foldFromTypes = [](const InferContext &ctx, mm::IAllocator &) -> std::optional<slot_t> {
            const auto shape = ctx.facts(0).shape;
            if (!shape) {
                return std::nullopt;
            }
            int64_t count = 1;
            for (const std::optional<int64_t> &d : *shape) {
                if (!d) {
                    return std::nullopt;
                }
                count *= *d;
            }
            return camel::core::rtdata::toSlot(static_cast<camel::core::rtdata::Int64>(count));
        }});
    defs.push_back(
        OpDef{
            .name           = "dim",
            .exports        = {"dim"},
            .params         = {{"t", ParamKind::TensorLike}, {"axis", ParamKind::Int}},
            .resultDoc      = "int",
            .infer          = intScalar,
            .kernel         = &positionally<dimKernel>,
            .traits         = {},
            .withAfterNorm  = true,
            .ordinaryParams = 1,
            // The axis is a position counted from 0, and a negative one is refused when the
            // operator runs (`dimKernel`, "an axis is a position counted from 0"). The fold
            // declines it rather than reading it from the last extent: an answer here would be the
            // same call answered two ways, by whether the type states the extents.
            .foldFromTypes = [](const InferContext &ctx,
                                mm::IAllocator &) -> std::optional<slot_t> {
                const auto shape   = ctx.facts(0).shape;
                const auto axisArg = ctx.constInt(1);
                if (!shape || !axisArg || *axisArg < 0) {
                    return std::nullopt;
                }
                const auto rank = static_cast<int64_t>(shape->size());
                if (*axisArg >= rank || !(*shape)[static_cast<size_t>(*axisArg)].has_value()) {
                    return std::nullopt;
                }
                return camel::core::rtdata::toSlot(
                    static_cast<camel::core::rtdata::Int64>(
                        *(*shape)[static_cast<size_t>(*axisArg)]));
            }});

    // sum_to(t, at) is `::<T>(t: T[..], at: int[])`: a tensor and the extents its leading-axis
    // reduction answers at. The target is the list itself -- a plain `int[]`, not another tensor
    // read for its shape -- so no value of the program stands in for a length (the extents are the
    // primal's runtime shape, which is what a list is, and not the type, which is what a tensor
    // operand's facts are).
    //
    // The kernel admits f32 and f64 and refuses int64 and bool by name (design principles 7.1: no
    // conversion to reach an arm); the result is at the input's element type, which is also the
    // gradient's width (design principles 12.1).
    defs.push_back(internal(
        "sum_to",
        {{"t", ParamKind::Tensor}, {"at", ParamKind::IntArray}},
        sumToInfer,
        &sumToKernel,
        &reductionCost));
    defs.push_back(internal(
        "sum_to_stated",
        {{"t", ParamKind::Tensor}, {"at", ParamKind::IntArray}, {"extents", ParamKind::IntArray}},
        sumToInfer,
        &sumToStatedKernel,
        &reductionCost));
    defs.push_back(internal(
        "broadcast_like",
        {{"g", ParamKind::TensorOrScalar}, {"like", ParamKind::Tensor}},
        gradientLikeTyped(1),
        &broadcastLikeKernel,
        &broadcastCost));
    defs.push_back(internal(
        "expand_axis",
        {{"g", ParamKind::Tensor},
         {"like", ParamKind::Tensor},
         {"axis", ParamKind::Int},
         {"keepdims", ParamKind::Bool, true}},
        gradientLikeTyped(1),
        &expandAxisKernel,
        &broadcastCost));
    defs.push_back(internal(
        "gelu_grad",
        {{"x", ParamKind::Tensor}, {"dy", ParamKind::Tensor}},
        gradientLikeTyped(0),
        &geluGradKernel,
        &elementwiseCost));
    defs.push_back(internal(
        "erf_grad",
        {{"x", ParamKind::Tensor}, {"dy", ParamKind::Tensor}},
        gradientLikeTyped(0),
        &erfGradKernel,
        &elementwiseCost));
    // `layer_norm_grad` is public, and `softmax_grad` (in `reduction_ops`) is the precedent: the
    // reverse half's helper, with a source-level name, for a caller that needs the same derivative.
    // The caller here is `layer_norm`'s *forward* law (`stdlib/rulesets/jvp.cml#jvp_layer_norm`).
    // A layer normalization reduces each lane over the trailing block `gamma` covers, and no
    // operator in the library reduces over such a block -- `mean_axis` and its neighbours take one
    // axis -- so the tangent cannot be written as a rule's own arithmetic the way `jvp_sum`'s can.
    // It is written with this operator instead: with `which = 0` and `gamma` replaced by ones this
    // answers `J dx`, because `J = inv * (I - e eT / n - xhat xhatT / n)` is symmetric and the
    // operator answers `J (gamma * dy)`. That is one writing of the normalization's derivative,
    // used in both directions, rather than a second copy of it beside this one.
    defs.push_back(
        OpDef{
            .name    = "layer_norm_grad",
            .exports = {"layer_norm_grad"},
            .params =
                {{"x", ParamKind::Tensor},
                 {"gamma", ParamKind::Tensor},
                 {"dy", ParamKind::Tensor},
                 {"which", ParamKind::Int},
                 {"eps", ParamKind::Number, true}},
            .resultDoc = "float[...]",
            .infer     = layerNormGradInfer,
            .kernel    = &layerNormGradKernel,
            .traits    = {},
            .cost      = &elementwiseCost});
    defs.push_back(internal(
        "matmul_grad_lhs",
        {{"dy", ParamKind::Tensor}, {"lhs", ParamKind::Tensor}, {"rhs", ParamKind::Tensor}},
        gradientLikeTyped(1),
        &matmulGradKernel<true>,
        &matmulGradCost));
    defs.push_back(internal(
        "matmul_grad_rhs",
        {{"dy", ParamKind::Tensor}, {"lhs", ParamKind::Tensor}, {"rhs", ParamKind::Tensor}},
        gradientLikeTyped(2),
        &matmulGradKernel<false>,
        &matmulGradCost));
    defs.push_back(internal(
        "cast_like",
        {{"g", ParamKind::Tensor}, {"like", ParamKind::Tensor}},
        castLikeInfer,
        &castLikeKernel,
        &elementwiseCost));
    defs.push_back(internal(
        "permute_inverse",
        {{"g", ParamKind::Tensor}, {"perm", ParamKind::IntArray}},
        permuteInverseInfer,
        &permuteInverseKernel,
        &layoutCost));
    setVjp(defs, "sum_to", &sumToVjp);
    setVjp(defs, "sum_to_stated", &sumToStatedVjp);
    setVjp(defs, "broadcast_like", &broadcastLikeVjp);
    setVjp(defs, "expand_axis", &expandAxisVjp);
    setVjp(defs, "cast_like", &castLikeVjp);
    setVjp(defs, "permute_inverse", &permuteInverseVjp);
    setVjp(defs, "zeros_like", &camel::core::noGradient);
    setVjp(defs, "ones_like", &camel::core::noGradient);
    // numel and dim answer with an integer, and a discrete value's derivative is zero by
    // definition (design principles 12.1): reading a shape is locally constant in the tensor it
    // reads. Without a rule the backward pass, which visits any operator one of whose inputs is
    // active, refused them with "no derivative rule" — a shape query in a loss was refused
    // although its contribution is exactly zero, exactly as `shape` already was.
    setVjp(defs, "numel", &camel::core::noGradient);
    setVjp(defs, "dim", &camel::core::noGradient);
    return defs;
}

void registerTensorTangentSpace() {
    // A tensor is a numeric array, so the code the tangent space and the discrete predicate are
    // registered for is the array's. The space is the tensor's own: summing two gradients and
    // writing the zero gradient are tensor operations (`tensor:add`, `tensor:zeros_like`), which
    // answer at the tensor's dtype and shape. The array kind's space (`:tangent/add_arr`,
    // `:tangent/zeros_arr`) is the one for an array whose elements are values the core holds one
    // slot each: it sums through `get<slot_t>` and answers a slot array, which is not a numeric
    // tensor. A tensor gradient that came back as one left the next tensor operator reading a
    // value its type does not promise — expand_axis on the gradient of a mean_axis, which is the
    // `export_grad_mean` crash. The tangent type of an array is taken from its element type
    // (derivative.cpp's `computeTangent`), so nothing states one here: a tensor's element type
    // is always in its type. The space owns the
    // tensors of the array code and not the arrays of values that share it — an array of
    // structs, tuples or arrays keeps the core's array space (`:tangent/add_arr`,
    // `:tangent/zeros_arr`), which answers for the values this one does not own.
    camel::core::TangentSpace space;
    space.owns         = &isTensorType;
    space.addUri       = "tensor:add";
    space.zerosLikeUri = "tensor:zeros_like";
    // One row's gradient goes back to its row: a round of a loop over a tensor takes the row an
    // index names, so the scatter has to write a row of the tensor's own dtype and width.
    // `tensor:row_add_at(acc, index, row)` is that scatter, the single-index counterpart of
    // `tensor:take_grad`.
    space.scatterUri = "tensor:row_add_at";
    camel::core::DerivativeRegistry::instance().setTangentSpace(
        camel::core::type::TypeCode::Array, std::move(space));
    camel::core::DerivativeRegistry::instance().setDiscretePredicate(
        camel::core::type::TypeCode::Array, &tensorIsDiscrete);
}

} // namespace camel::tensor::ops
