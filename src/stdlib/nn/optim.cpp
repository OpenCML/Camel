// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Optimizers over parameter trees (see optim.h).
 */

#include "optim.h"

#include "state.h"

#include "../tensor/dtype.h"
#include "../tensor/kernels/elementwise.h"
#include "../tensor/kernels/update.h"
#include "../tensor/npy.h"
#include "../tensor/tensor.h"
#include "../tensor/type.h"
#include "adam_correction.h"

#include "camel/core/context/context_fwd.h"
#include "camel/core/derivative.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/utils/type.h"

#include <bit>
#include <cmath>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string_view>

namespace camel::nn {

namespace {

namespace mm = camel::core::mm;
namespace k  = camel::tensor::kernels;
using camel::core::aggregateElement;
using camel::core::aggregateSize;
using camel::core::gradientElementIndex;
using camel::core::gradientTypeOf;
using camel::core::isAggregate;
using camel::core::context::Context;
using camel::core::error::RuntimeDiag;
using camel::core::error::throwRuntimeFault;
using camel::core::rtdata::Float64;
using camel::core::rtdata::fromSlot;
using camel::core::rtdata::Int64;
using camel::core::rtdata::toSlot;
using camel::core::type::FunctionType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::type_vec_t;
using camel::core::type::TypeCode;
using camel::tensor::Array;
using camel::tensor::createTensorAt;
using camel::tensor::viewTensor;

using camel::core::OperId;

// ---------------------------------------------------------------- tree walking

/// Updates one trainable leaf. `in` holds the leaf of the primal tree followed by the leaves of
/// the tangent-shaped trees; `out` receives the new primal leaf followed by new tangent leaves.
using LeafUpdate = std::function<void(
    OperId op, Type *leafType, std::span<const slot_t> in, std::span<slot_t> out)>;

camel::core::rtdata::Object *newAggregate(Type *type) {
    const size_t size = aggregateSize(type);
    if (type->code() == TypeCode::Struct) {
        return ::Struct::createAt(std::source_location::current(), size, mm::autoSpace());
    }
    return ::Tuple::createAt(std::source_location::current(), size, mm::autoSpace());
}

slot_t elementOf(Type *type, slot_t value, size_t index) {
    if (type->code() == TypeCode::Array) {
        return fromSlot<::Array *>(value)->get<slot_t>(index);
    }
    if (type->code() == TypeCode::Struct) {
        return fromSlot<::Struct *>(value)->get<slot_t>(index);
    }
    return fromSlot<::Tuple *>(value)->get<slot_t>(index);
}

void setElement(Type *type, slot_t aggregate, size_t index, slot_t value) {
    if (type->code() == TypeCode::Array) {
        fromSlot<::Array *>(aggregate)->set<slot_t>(
            index, value, tt::as_ptr<camel::core::type::ArrayType>(type));
        return;
    }
    if (type->code() == TypeCode::Struct) {
        fromSlot<::Struct *>(aggregate)->set<slot_t>(
            index,
            value,
            tt::as_ptr<camel::core::type::StructType>(type));
    } else {
        fromSlot<::Tuple *>(aggregate)->set<slot_t>(index, value, tt::as_ptr<TupleType>(type));
    }
}

/// A trainable leaf that is a tensor, in whichever spelling its type uses (`f32[4, 4]`, `f32[..]`,
/// `f32[]`): a numeric array is one tensor, not an array of its elements.
bool isTensorLeaf(Type *type) { return camel::tensor::isTensorType(type); }

/// Rebuilds one array of a trainable tree, element by element and with the length the primal
/// value has. An array is walked like a record: its tangent is the array of its elements'
/// tangents (design principles 12.1), so `blocks.0.wq` and `blocks.1.wq` are separate leaves.
void walk(
    Type *type, std::span<const slot_t> in, std::span<slot_t> out, OperId op,
    const LeafUpdate &leaf);

/// A rebuilt child that equals one of its inputs is borrowed by the caller (a comment on a
/// non-trainable field, or the shared moments of a step); anything else is a fresh value whose
/// count the parent now holds after its set.
bool isBorrowedResult(slot_t value, std::span<const slot_t> inputs) {
    for (const slot_t input : inputs) {
        if (input == value)
            return true;
    }
    return false;
}

void releaseOwnedWalkResults(
    Type *primalType, Type *tangentType, std::span<const slot_t> outputs,
    std::span<const slot_t> inputs) {
    for (size_t t = 0; t < outputs.size(); ++t) {
        Type *outType = t == 0 ? primalType : tangentType;
        if (outType == nullptr || !outType->isGCTraced())
            continue;
        if (isBorrowedResult(outputs[t], inputs))
            continue;
        if (auto *object = fromSlot<camel::core::rtdata::Object *>(outputs[t]))
            object->releaseCount();
    }
}

void walkArray(
    Type *type, std::span<const slot_t> in, std::span<slot_t> out, OperId op,
    const LeafUpdate &leaf) {
    auto *arrayType     = tt::as_ptr<camel::core::type::ArrayType>(type);
    Type *const tangent = gradientTypeOf(type);
    if (tangent == nullptr) {
        throw std::invalid_argument("the optimizer was given an array without a tangent");
    }
    for (slot_t input : in)
        fromSlot<::Array *>(input)->requireHostElements(op);
    auto *const primal     = fromSlot<::Array *>(in[0]);
    const size_t length    = primal->size();
    auto *tangentArrayType = tt::as_ptr<camel::core::type::ArrayType>(tangent);
    out[0]                 = toSlot<::Array *>(
        ::Array::createAt(std::source_location::current(), mm::autoSpace(), length));
    for (size_t t = 1; t < out.size(); ++t) {
        out[t] = toSlot<::Array *>(
            ::Array::createAt(std::source_location::current(), mm::autoSpace(), length));
    }
    std::vector<slot_t> childIn(in.size()), childOut(out.size());
    for (size_t i = 0; i < length; ++i) {
        childIn[0] = primal->get<slot_t>(i);
        for (size_t t = 1; t < in.size(); ++t) {
            childIn[t] = fromSlot<::Array *>(in[t])->get<slot_t>(i);
        }
        walk(arrayType->elemType(), childIn, childOut, op, leaf);
        fromSlot<::Array *>(out[0])->set<slot_t>(i, childOut[0], arrayType);
        for (size_t t = 1; t < out.size(); ++t) {
            fromSlot<::Array *>(out[t])->set<slot_t>(i, childOut[t], tangentArrayType);
        }
        releaseOwnedWalkResults(
            arrayType->elemType(),
            tangentArrayType->elemType(),
            childOut,
            childIn);
    }
}

/// Walks a primal tree of type `type` together with tangent-shaped trees, rebuilding all of
/// them with `leaf` applied to every trainable leaf.
void walk(
    Type *type, std::span<const slot_t> in, std::span<slot_t> out, OperId op,
    const LeafUpdate &leaf) {
    // A tensor is one trainable leaf whichever spelling its type uses, and the test comes first:
    // `Tensor` and `f32[m, n]` are both numeric arrays (`isTensorLeaf`), and the transitional
    // `Tensor` carries the code of a native array too, so asking by code alone took a model's
    // tensor for an array of tensors and walked the elements of the leaf as if each were a leaf.
    // The parameter then came back as a length-1-extent array with no element type at all -- a
    // `[null, null]` value whose next `matmul`/`to_bytes` refused -- because `walkArray` builds its
    // result with `Array::create(mm::autoSpace(), length)`, the slot-array convenience that states
    // no element type (see `saveLeaves` below, which asks this question in this order).
    if (isTensorLeaf(type)) {
        leaf(op, type, in, out);
        return;
    }
    if (type->code() == TypeCode::Array) {
        walkArray(type, in, out, op, leaf);
        return;
    }
    if (!isAggregate(type)) {
        leaf(op, type, in, out);
        return;
    }
    Type *tangent = gradientTypeOf(type);
    out[0]        = toSlot<camel::core::rtdata::Object *>(newAggregate(type));
    for (size_t t = 1; t < out.size(); ++t) {
        out[t] = toSlot<camel::core::rtdata::Object *>(newAggregate(tangent));
    }
    std::vector<slot_t> childIn(in.size()), childOut(out.size());
    for (size_t i = 0; i < aggregateSize(type); ++i) {
        Type *elemType      = aggregateElement(type, i);
        const auto position = gradientElementIndex(type, i);
        if (!position) {
            setElement(type, out[0], i, elementOf(type, in[0], i)); // not trainable: kept
            continue;
        }
        childIn[0] = elementOf(type, in[0], i);
        for (size_t t = 1; t < in.size(); ++t) {
            childIn[t] = elementOf(tangent, in[t], *position);
        }
        walk(elemType, childIn, childOut, op, leaf);
        setElement(type, out[0], i, childOut[0]);
        for (size_t t = 1; t < out.size(); ++t) {
            setElement(tangent, out[t], *position, childOut[t]);
        }
        releaseOwnedWalkResults(elemType, gradientTypeOf(elemType), childOut, childIn);
    }
}

// ---------------------------------------------------------------- leaves

/// The element type of a tensor leaf: the one its value has. It is read, never converted: a leaf
/// whose type states an element type and its value always agree (the slot refuses a value of
/// another type), and a leaf whose type states none has its element type written in its value
/// alone -- `full([3, 2], 0.1)` is an f64 tensor, and "unstated" means the type does not say it,
/// not that the value is f32. A written element type is kept exactly and is never narrowed either
/// (design principles 8.4: the element type is exact; computing at a lower precision than the
/// program wrote would need the `change_precision` permission of 7.2-7.3).
TypeCode leafElementType(const Array *t) {
    const TypeCode dtype = t->dtype();
    if (dtype != TypeCode::Float32 && dtype != TypeCode::Float64) {
        // An element type that is not a floating one has no tangent (`tensorTangentType`), so no
        // such leaf reaches an optimizer. Naming it instead of converting it keeps the rule in one
        // place.
        throw std::invalid_argument(std::format(
            "a tensor leaf of element type {} is not trainable",
            camel::tensor::elementTypeSpelling(dtype)));
    }
    return dtype;
}

/// The leaf's tensor, as its value is: nothing converts it on the way in, and the pointer this
/// returns is read at the value's own element type by every caller (`dataAs<float>` only for an f32
/// leaf), so the bytes of an f64 leaf are never copied through a float local.
const Array *leafTensor(slot_t slot) { return fromSlot<Array *>(slot); }

/// A fresh tensor with `t`'s shape and `t`'s element type: `t` is the leaf's own value
/// (`leafTensor`), and an output of another type would change the leaf's element type on the way
/// out.
Array *newLike(const Array *t, const std::source_location &site = std::source_location::current()) {
    return createTensorAt(site, t->dtype(), t->shapeSpan(), mm::autoSpace());
}

void requireSameShape(const Array *param, const Array *grad, const char *op) {
    if (!param->sameShape(grad)) {
        throw std::invalid_argument(
            std::format("{}: gradient shape differs from its parameter", op));
    }
}

double floatValue(Type *type, slot_t slot) {
    return type->code() == TypeCode::Float32 ? fromSlot<float>(slot) : fromSlot<Float64>(slot);
}

slot_t floatSlot(Type *type, double value) {
    return type->code() == TypeCode::Float32 ? toSlot<float>(static_cast<float>(value))
                                             : toSlot<Float64>(value);
}

LeafUpdate sgdLeaf(double lr) {
    return [lr](OperId op, Type *type, std::span<const slot_t> in, std::span<slot_t> out) {
        const bool tensor = isTensorLeaf(type);
        const Array *p    = tensor ? leafTensor(in[0]) : nullptr;
        const Array *g    = tensor ? leafTensor(in[1]) : nullptr;
        if (tensor)
            requireSameShape(p, g, "sgd");
        // User gradients carry discrete fields in their original positions. Those fields have
        // no update channel, so neither their representation nor their value changes.
        if (camel::core::machineryTangentTypeOf(type) == nullptr) {
            out[0] = in[0];
            return;
        }
        if (!tensor) {
            out[0] = floatSlot(type, floatValue(type, in[0]) - lr * floatValue(type, in[1]));
            return;
        }
        p->requireHostElements(op);
        g->requireHostElements(op);
        Array *next = newLike(p);
        // One step per element at the leaf's own element type, with the rate rounded to it: an f32
        // leaf keeps the f32 arithmetic it had, and an f64 leaf -- a written one or one whose type
        // states no element type and whose value is f64 -- keeps the f64 one (no float local stands
        // between the leaf's bytes and the result).
        if (p->dtype() == TypeCode::Float32) {
            const float *pp = p->dataAs<float>(), *pg = g->dataAs<float>();
            float *pn       = next->dataAs<float>();
            const auto rate = static_cast<float>(lr);
            for (uint64_t i = 0; i < p->numel(); ++i) {
                pn[i] = pp[i] - rate * pg[i];
            }
        } else {
            const double *pp = p->dataAs<double>(), *pg = g->dataAs<double>();
            double *pn       = next->dataAs<double>();
            for (uint64_t i = 0; i < p->numel(); ++i) {
                pn[i] = pp[i] - lr * pg[i];
            }
        }
        out[0] = toSlot<Array *>(next);
    };
}

/// One calculation per step, shared by all trainable leaves.
k::AdaptiveUpdateRates adamRates(ArgsView &args, size_t first, int64_t step) {
    const auto number = [&](size_t offset, double fallback) {
        const size_t i = first + offset;
        return i < args.size() ? floatValue(args.type(i), args.get<slot_t>(i)) : fallback;
    };
    const double b1 = number(1, 0.9), b2 = number(2, 0.999);
    return {
        .lr       = floatValue(args.type(first), args.get<slot_t>(first)),
        .beta1    = b1,
        .beta2    = b2,
        .eps      = number(3, 1e-8),
        .correct1 = 1.0 - std::pow(b1, static_cast<double>(step)),
        .correct2 = 1.0 - std::pow(b2, static_cast<double>(step))};
}

/// in: param, grad, m, v; out: param, m, v.
LeafUpdate adamLeaf(k::AdaptiveUpdateRates rates) {
    return [rates](OperId op, Type *type, std::span<const slot_t> in, std::span<slot_t> out) {
        const bool tensor = isTensorLeaf(type);
        const Array *p    = tensor ? leafTensor(in[0]) : nullptr;
        const Array *g    = tensor ? leafTensor(in[1]) : nullptr;
        const Array *m    = tensor ? leafTensor(in[2]) : nullptr;
        const Array *v    = tensor ? leafTensor(in[3]) : nullptr;
        if (tensor) {
            requireSameShape(p, g, "adam");
            requireSameShape(p, m, "adam");
            requireSameShape(p, v, "adam");
        }
        if (camel::core::machineryTangentTypeOf(type) == nullptr) {
            out[0] = in[0];
            out[1] = in[2];
            out[2] = in[3];
            return;
        }
        if (!tensor) {
            double np, nm, nv;
            k::adaptiveUpdateOne(
                rates,
                floatValue(type, in[0]),
                floatValue(type, in[1]),
                floatValue(type, in[2]),
                floatValue(type, in[3]),
                np,
                nm,
                nv);
            out[0] = floatSlot(type, np);
            out[1] = floatSlot(type, nm);
            out[2] = floatSlot(type, nv);
            return;
        }
        for (const Array *input : {p, g, m, v})
            input->requireHostElements(op);
        Array *np = newLike(p), *nm = newLike(p), *nv = newLike(p);
        // One pass over whole tensors, in double per element, split by the tensor module's grain
        // policy; the values are bit for bit those of the element-by-element loop it replaces. The
        // leaf's own element type decides which pass and which buffers: the f32 one computes in
        // double and rounds once on the store, and the f64 one keeps the double result, so neither
        // narrows the leaf (the accumulation width is the design's, the value's type is the
        // program's).
        if (p->dtype() == TypeCode::Float32) {
            k::adaptiveUpdate(
                static_cast<int64_t>(p->numel()),
                rates,
                p->dataAs<float>(),
                g->dataAs<float>(),
                m->dataAs<float>(),
                v->dataAs<float>(),
                np->dataAs<float>(),
                nm->dataAs<float>(),
                nv->dataAs<float>());
        } else {
            k::adaptiveUpdate64(
                static_cast<int64_t>(p->numel()),
                rates,
                p->dataAs<double>(),
                g->dataAs<double>(),
                m->dataAs<double>(),
                v->dataAs<double>(),
                np->dataAs<double>(),
                nm->dataAs<double>(),
                nv->dataAs<double>());
        }
        out[0] = toSlot<Array *>(np);
        out[1] = toSlot<Array *>(nm);
        out[2] = toSlot<Array *>(nv);
    };
}

/// in: param; out: param (unchanged), zero, zero.
void zerosLeaf(OperId, Type *type, std::span<const slot_t> in, std::span<slot_t> out) {
    out[0] = in[0];
    if (!isTensorLeaf(type)) {
        out[1] = out[2] = floatSlot(type, 0.0);
        return;
    }
    const auto *p = fromSlot<Array *>(in[0]);
    // The moments are tensors of the leaf's own element type -- the value's (`leafElementType`) --
    // so an f64 leaf's moments are f64 and a step of it stays f64 (an f32 moment would move the
    // parameter, which is what the guard test/cases/modules/optim/native_dtype_exact.cml pins), and
    // a leaf whose type states no element type gets the moments its value asks for.
    const TypeCode dtype =
        camel::core::machineryTangentTypeOf(type) == nullptr ? p->dtype() : leafElementType(p);
    for (size_t t = 1; t <= 2; ++t) {
        out[t] = toSlot<Array *>(createTensorAt(
            std::source_location::current(),
            dtype,
            p->shapeSpan(),
            mm::autoSpace(),
            true));
    }
}

// ---------------------------------------------------------------- kernels

template <typename Fn> slot_t runOptimizer(const char *name, Fn &&body) {
    try {
        return body();
    } catch (const camel::core::error::RuntimeFault &) {
        throw;
    } catch (const std::exception &e) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, std::format("nn.{}: {}", name, e.what()));
    }
}

double numberArg(ArgsView &norm, size_t index) {
    return floatValue(norm.type(index), norm.get<slot_t>(index));
}

slot_t sgdKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("sgd", [&] {
        const std::array<slot_t, 2> in{norm.get<slot_t>(0), norm.get<slot_t>(1)};
        std::array<slot_t, 1> out{};
        walk(norm.type(0), in, out, norm.oper(), sgdLeaf(numberArg(norm, 2)));
        Type *type = norm.type(0);
        // A leaf the optimizer does not change is handed back as the input value itself; the
        // caller owns what it answers, so that borrowed value needs a count of its own.
        if (type != nullptr && type->isGCTraced() && isBorrowedResult(out[0], in)) {
            if (auto *object = fromSlot<camel::core::rtdata::Object *>(out[0]))
                object->retainCount();
        }
        return out[0];
    });
}

/// Adam's trees: first and second moments, shaped like the gradient of `params`.
TupleType *momentsType(Type *params) {
    Type *tangent = gradientTypeOf(params);
    return TupleType::create(std::vector<Type *>{tangent, tangent});
}

::Tuple *makeTuple(TupleType *type, std::initializer_list<slot_t> fields) {
    auto *tuple =
        ::Tuple::createAt(std::source_location::current(), fields.size(), mm::autoSpace());
    size_t i    = 0;
    for (const auto field : fields)
        tuple->set<slot_t>(i++, field, type);
    return tuple;
}

::Tuple *zeroMoments(OperId op, Type *type, slot_t params) {
    const std::array<slot_t, 1> in{params};
    std::array<slot_t, 3> out{};
    walk(type, in, out, op, zerosLeaf);
    ::Tuple *moments = makeTuple(momentsType(type), {out[1], out[2]});
    releaseOwnedWalkResults(type, gradientTypeOf(type), out, in);
    return moments;
}

void checkStateType(OptimizerStateObject *state, TupleType *expected) {
    // Type sharpening can refine a model on only one side of the call.
    if (!state->treesType()->assignableFrom(expected) &&
        !expected->assignableFrom(state->treesType()))
        throw std::invalid_argument("the state was created for a model of another shape");
}

std::array<slot_t, 3> updateTrees(
    OperId op, Type *type, slot_t params, slot_t gradient, ::Tuple *moments,
    const k::AdaptiveUpdateRates &rates) {
    const std::array<slot_t, 4> in{
        params,
        gradient,
        moments->get<slot_t>(0),
        moments->get<slot_t>(1)};
    std::array<slot_t, 3> out{};
    walk(type, in, out, op, adamLeaf(rates));
    return out;
}

slot_t packState(
    ::Tuple *moments, TupleType *type, int64_t step, Array *clock = nullptr,
    const std::source_location &site = std::source_location::current()) {
    return toSlot<OptimizerStateObject *>(
        OptimizerStateObject::createAt(site, moments, type, step, mm::autoSpace(), clock));
}

slot_t adamStateKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("adam_state", [&] {
        auto *type = norm.type(0);
        return packState(zeroMoments(norm.oper(), type, norm.get<slot_t>(0)), momentsType(type), 0);
    });
}

slot_t adamKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("adam", [&] {
        auto *type    = norm.type(0);
        auto *state   = norm.get<OptimizerStateObject *>(2);
        auto *moments = momentsType(type);
        checkStateType(state, moments);
        const auto step = state->step() + 1;
        const std::array<slot_t, 4> in{
            norm.get<slot_t>(0),
            norm.get<slot_t>(1),
            state->trees()->get<slot_t>(0),
            state->trees()->get<slot_t>(1)};
        const auto out = updateTrees(
            norm.oper(),
            type,
            norm.get<slot_t>(0),
            norm.get<slot_t>(1),
            state->trees(),
            adamRates(norm, 3, step));
        const auto next   = packState(makeTuple(moments, {out[1], out[2]}), moments, step);
        const auto result = toSlot(
            makeTuple(TupleType::create({type, OptimizerStateType::Default()}), {out[0], next}));
        releaseOwnedWalkResults(type, gradientTypeOf(type), out, in);
        fromSlot<camel::core::rtdata::Object *>(next)->releaseCount();
        return result;
    });
}

// Internal graph decomposition of the public optimizer. The state handle and step are host
// values. The parameter and moment trees are ordinary graph values with their own placement.
slot_t adamZeroTreesKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("adam_state", [&] {
        return toSlot(zeroMoments(norm.oper(), norm.type(0), norm.get<slot_t>(0)));
    });
}

slot_t adamUnpackKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("adam", [&] {
        mm::NoCollectionScope noCollection;
        auto *state   = norm.get<OptimizerStateObject *>(1);
        auto *moments = momentsType(norm.type(0));
        checkStateType(state, moments);
        const auto step = state->step() + 1;
        const auto r    = adamRates(norm, 2, step);
        auto *ratesType = TupleType::create(type_vec_t(6, Type::Float64()));
        auto *rates     = makeTuple(
            ratesType,
            {toSlot(r.lr),
             toSlot(r.beta1),
             toSlot(r.beta2),
             toSlot(r.eps),
             toSlot(r.correct1),
             toSlot(r.correct2)});
        if (core::attr::valueOf(norm.attrs(), core::attr::key(kAdamStateClockAttr)) !=
            core::attr::unit()) {
            const auto result = toSlot(makeTuple(
                TupleType::create({moments, ratesType, Type::Int64()}),
                {toSlot(state->trees()), toSlot(rates), toSlot(step)}));
            rates->releaseCount();
            return result;
        }

        auto *clock     = state->clock();
        auto *clockType = OptimizerStateObject::clockType();
        bool freshClock = false;
        if (!clock) {
            clock = Array::createAt(
                std::source_location::current(),
                mm::autoSpace(),
                clockType,
                kAdamClockShape);
            clock->set<Int64>(0, state->step());
            freshClock = true;
        }
        const auto guarded =
            correction::matchesPair(r.beta1, r.beta2, step, r.correct1, r.correct2);
        const auto result = toSlot(makeTuple(
            TupleType::create({moments, ratesType, Type::Int64(), clockType, Type::Int64()}),
            {toSlot(state->trees()),
             toSlot(rates),
             toSlot(step),
             toSlot(clock),
             toSlot(int64_t(guarded))}));
        rates->releaseCount();
        if (freshClock)
            clock->releaseCount();
        return result;
    });
}

slot_t adamRatesStepKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("adam", [&] {
        mm::NoCollectionScope noCollection;
        const auto *clock = norm.get<Array *>(0);
        if (!clock || clock->rank() != 1 || clock->size() != 1 || clock->dtype() != TypeCode::Int64)
            throw std::invalid_argument("Adam clock must be i64[1]");
        const auto step =
            std::bit_cast<int64_t>(std::bit_cast<uint64_t>(clock->get<Int64>(0)) + uint64_t{1});
        auto *type = OptimizerStateObject::clockType();
        auto *next = Array::createAt(
            std::source_location::current(),
            mm::autoSpace(),
            type,
            kAdamClockShape);
        next->set<Int64>(0, step);
        slot_t result = toSlot(makeTuple(
            TupleType::create({Type::Float64(), Type::Float64(), type}),
            {norm.slot(3), norm.slot(4), toSlot(next)}));
        next->releaseCount();
        return result;
    });
}

slot_t adamUpdateTreesKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("adam", [&] {
        if (norm.size() != 4 && norm.size() != 9)
            throw std::invalid_argument("Adam update requires two moments and six rates");
        const auto *tuple = norm.size() == 4 ? norm.get<::Tuple *>(3) : nullptr;
        const auto rate   = [&](size_t i) {
            return tuple ? tuple->get<double>(i) : norm.get<double>(i + 3);
        };
        const k::AdaptiveUpdateRates rates{
            .lr       = rate(0),
            .beta1    = rate(1),
            .beta2    = rate(2),
            .eps      = rate(3),
            .correct1 = rate(4),
            .correct2 = rate(5)};
        auto *p        = norm.type(0);
        auto *g        = gradientTypeOf(p);
        auto *moments  = norm.get<::Tuple *>(2);
        const auto out =
            updateTrees(norm.oper(), p, norm.get<slot_t>(0), norm.get<slot_t>(1), moments, rates);
        const std::array<slot_t, 4> in{
            norm.get<slot_t>(0),
            norm.get<slot_t>(1),
            moments->get<slot_t>(0),
            moments->get<slot_t>(1)};
        const slot_t result =
            toSlot(makeTuple(TupleType::create({p, g, g}), {out[0], out[1], out[2]}));
        releaseOwnedWalkResults(p, g, out, in);
        return result;
    });
}

slot_t adamPackKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("adam", [&] {
        mm::NoCollectionScope noCollection;
        const bool carriesClock =
            norm.size() == 3 &&
            core::attr::valueOf(norm.attrs(), core::attr::key(kAdamStateClockAttr)) ==
                core::attr::unit();
        auto *trees = norm.get<::Tuple *>(0);
        auto *clock = carriesClock ? norm.arrayValue(2) : nullptr;
        // The state keeps one count of the trees and of the clock; both are inputs here.
        if (trees != nullptr)
            trees->retainCount();
        if (clock != nullptr)
            clock->retainCount();
        return packState(trees, tt::as_ptr<TupleType>(norm.type(0)), norm.get<int64_t>(1), clock);
    });
}

// ---------------------------------------------------------------- checkpoints

/// Saves every tensor leaf of `value` as <dir>/<path>.npy, the path joining struct field names
/// and tuple indices with dots.
void saveLeaves(
    Type *type, slot_t value, const std::filesystem::path &dir, const std::string &path) {
    if (isTensorLeaf(type)) {
        auto *array = fromSlot<Array *>(value);
        array->requireHostElements("nn:save_params");
        camel::tensor::saveNpy(array, dir / (path + ".npy"));
        return;
    }
    if (type->code() == TypeCode::Array) {
        // An array's elements are named by their index, like a tuple's: `blocks.0.wq` and
        // `blocks.1.wq` are the two blocks, whichever the model calls them.
        auto *arrayType = tt::as_ptr<camel::core::type::ArrayType>(type);
        auto *array     = fromSlot<::Array *>(value);
        array->requireHostElements("nn:save_params");
        for (size_t i = 0; i < array->size(); ++i) {
            const std::string name = std::to_string(i);
            saveLeaves(
                arrayType->elemType(),
                array->get<slot_t>(i),
                dir,
                path.empty() ? name : path + "." + name);
        }
        return;
    }
    if (!isAggregate(type)) {
        return; // scalars and other members are not tensors
    }
    for (size_t i = 0; i < aggregateSize(type); ++i) {
        const std::string name =
            type->code() == TypeCode::Struct
                ? std::string(tt::as_ptr<camel::core::type::StructType>(type)->fieldName(i))
                : std::to_string(i);
        saveLeaves(
            aggregateElement(type, i),
            elementOf(type, value, i),
            dir,
            path.empty() ? name : path + "." + name);
    }
}

// save_params(tree, dir)
slot_t saveParamsKernel(ArgsView &, ArgsView &norm, Context &) {
    return runOptimizer("save_params", [&] {
        const std::filesystem::path dir(norm.get<::String *>(1)->toString());
        std::filesystem::create_directories(dir);
        saveLeaves(norm.type(0), norm.get<slot_t>(0), dir, "");
        return NullSlot;
    });
}

// ---------------------------------------------------------------- types

bool isNumber(Type *t) {
    return t->code() == TypeCode::Float64 || t->code() == TypeCode::Float32 ||
           t->code() == TypeCode::Int64 || t->code() == TypeCode::Int32;
}

/// Whether `grads` can be the gradient of `params`.
/// Whether `grads` can be the gradient of `params`. Static facts (e.g. tensor shapes inferred for
/// a literal model) are ignored: the gradient is typed by the declared parameter types.
bool gradientOf(Type *params, Type *grads) {
    Type *tangent = gradientTypeOf(params);
    return tangent != nullptr && tangent->widened()->equals(grads->widened());
}

class OptimizerResolver final : public camel::core::type::FuncTypeResolver {
  public:
    enum class Kind { Sgd, AdamState, Adam };
    explicit OptimizerResolver(Kind kind) : kind_(kind) {}

    std::optional<FunctionType *> resolve(
        const type_vec_t &with, const type_vec_t &norm) const override {
        if (!with.empty() || norm.empty() || gradientTypeOf(norm[0]) == nullptr) {
            return std::nullopt;
        }
        Type *params = norm[0];
        camel::core::type::param_vec_t args;
        for (Type *t : norm) {
            args.emplace_back(t, false);
        }
        switch (kind_) {
        case Kind::Sgd:
            if (norm.size() != 3 || !gradientOf(params, norm[1]) || !isNumber(norm[2])) {
                return std::nullopt;
            }
            return FunctionType::create({}, args, params);
        case Kind::AdamState:
            if (norm.size() != 1) {
                return std::nullopt;
            }
            return FunctionType::create({}, args, OptimizerStateType::Default());
        case Kind::Adam: {
            if (norm.size() < 4 || norm.size() > 7 || !gradientOf(params, norm[1]) ||
                !OptimizerStateType::Default()->assignableFrom(norm[2])) {
                return std::nullopt;
            }
            for (size_t i = 3; i < norm.size(); ++i) {
                if (!isNumber(norm[i])) {
                    return std::nullopt;
                }
            }
            return FunctionType::create(
                {},
                args,
                TupleType::create(std::vector<Type *>{params, OptimizerStateType::Default()}));
        }
        }
        return std::nullopt;
    }

    std::string signature() const override {
        switch (kind_) {
        case Kind::Sgd:
            return "(params: P, grads: grad of P, lr: float) => P";
        case Kind::AdamState:
            return "(params: P) => OptimizerState";
        case Kind::Adam:
            return "(params: P, grads: grad of P, state: OptimizerState, lr: float, beta1?, "
                   "beta2?, eps?) => (P, OptimizerState)";
        }
        return "";
    }

  private:
    Kind kind_;
};

/// One operator of the module's optimizers, named once: its kernel key, what the module says about
/// it, and the group the Camel signatures call, when there is one. The URI a caller writes is
/// `nn:` and this key, so the key and the URI cannot drift apart, and a caller that has to name the
/// operator asks for the URI here instead of writing the list a second time.
struct OptimizerKernel {
    std::string_view key;
    operator_t kernel;
    /// Present when the signatures this module declares expose the operator as a group.
    std::optional<OptimizerResolver::Kind> resolver;
    /// It answers the tree it is handed: the plan counts the call as an update of that operand.
    bool reusesOperand = false;
    /// A pure operator over parameter trees. `save_params` writes files and is declared in
    /// `stdlib/nn.cml`, so it is neither.
    bool pure = true;
};

const OptimizerKernel kOptimizerKernels[] = {
    {"sgd", &sgdKernel, OptimizerResolver::Kind::Sgd, true},
    {"adam_state", &adamStateKernel, OptimizerResolver::Kind::AdamState},
    {"adam", &adamKernel, OptimizerResolver::Kind::Adam, true},
    {"adam_zero_trees", &adamZeroTreesKernel, std::nullopt},
    {"adam_unpack", &adamUnpackKernel, std::nullopt},
    {"adam_rates_step", &adamRatesStepKernel, std::nullopt},
    {"adam_update_trees", &adamUpdateTreesKernel, std::nullopt},
    {"adam_pack", &adamPackKernel, std::nullopt},
    // `save_params` keeps the module's other shapes: no group, no reuse, not a pure optimizer.
    {"save_params", &saveParamsKernel, std::nullopt, false, false},
};

std::string uriOf(std::string_view key) { return "nn:" + std::string(key); }

/// The group one optimizer's declaration calls: the entry of that name carries the URI and the
/// resolver, so a group and its kernel cannot drift apart. `optimizerOperatorGroups` writes the
/// names out as literals, which is how the declarations of `nn.cml` are read against the groups
/// the module exports.
oper_group_ptr_t optimizerOperatorGroup(std::string_view key) {
    for (const OptimizerKernel &entry : kOptimizerKernels) {
        if (entry.key == key && entry.resolver) {
            return OperatorGroup::create(
                std::string(key),
                {{uriOf(key), std::make_shared<OptimizerResolver>(*entry.resolver)}});
        }
    }
    throw std::logic_error(
        "nn: no optimizer kernel with a resolver is named '" + std::string(key) + "'");
}

} // namespace

const std::vector<oper_group_ptr_t> &optimizerOperatorGroups() {
    static const std::vector<oper_group_ptr_t> groups = {
        optimizerOperatorGroup("sgd"),
        optimizerOperatorGroup("adam_state"),
        optimizerOperatorGroup("adam"),
    };
    return groups;
}

std::unordered_map<std::string, operator_t> optimizerKernels() {
    std::unordered_map<std::string, operator_t> kernels;
    for (const OptimizerKernel &entry : kOptimizerKernels) {
        kernels.emplace(std::string(entry.key), entry.kernel);
    }
    return kernels;
}

std::vector<std::string> optimizerUris() {
    std::vector<std::string> uris;
    for (const OptimizerKernel &entry : kOptimizerKernels) {
        if (entry.pure) {
            uris.push_back(uriOf(entry.key));
        }
    }
    return uris;
}

std::vector<std::string> optimizerReusingUris() {
    std::vector<std::string> uris;
    for (const OptimizerKernel &entry : kOptimizerKernels) {
        if (entry.reusesOperand) {
            uris.push_back(uriOf(entry.key));
        }
    }
    return uris;
}

} // namespace camel::nn
