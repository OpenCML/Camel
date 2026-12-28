// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Gradient kernels (see gradient.h).
 */

#include "gradient.h"
#include "camel/core/rtdata/axis.h"
#include "shape_rules.h"

#include "cpu.h"
#include "gemm.h"
#include "layout.h"
#include "parallel.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>

namespace camel::tensor::kernels {

using type::TypeCode;

namespace {

/// The gradient kernels that carry a tensor as it is -- the backward of a broadcast (`sum_to`)
/// and the update kernels -- take the two float widths a gradient is written at: f32 and f64.
/// An integer or bool tensor, and the reduced widths bf16 and f16, are refused, naming the
/// argument type and the supported set, never narrowed (design principles 7.1: no implicit
/// conversion between numeric types). A caller that reads the result as f32 is therefore the f32
/// arm; the f64 arm reads it at f64 (`dtypeOf<T>`, dtype.h).
Tensor asFloat(const Array *t, mm::IAllocator &allocator) {
    (void)allocator;
    if (t->dtype() != TypeCode::Float32 && t->dtype() != TypeCode::Float64) {
        refuseTensorElementType(
            "the gradient kernels", t, {TypeCode::Float32, TypeCode::Float64});
    }
    return Tensor::share(t);
}

/// The element type of `asFloat`'s argument (f32 or f64): what the gradient is written at, what
/// its additions are done at and what one rounding stores back. The accumulator is the input's
/// element type, so an f32 sum keeps every bit it has today (f32 additions, f32 answer) and an
/// f64 sum adds f64s and rounds once into f64 (design principles 8.3: a float reduction returns its
/// input's element type and accumulates in f64). A bf16 or f16 arm would accumulate in f64 and
/// would need the half types' own store, so it is not added here.
template <TypeCode Code>
using SumElement = std::conditional_t<Code == TypeCode::Float64, double, float>;

std::string shapeText(std::span<const int64_t> shape) {
    std::string text = "[";
    for (size_t i = 0; i < shape.size(); ++i) {
        text += (i ? ", " : "") + std::to_string(shape[i]);
    }
    return text + "]";
}

/// Strides of `small` (right-aligned against `big`, broadcast axes stride 0), or throws when
/// `small` does not broadcast to `big`.
std::vector<int64_t>
broadcastStrides(std::span<const int64_t> small, std::span<const int64_t> big, const char *what) {
    if (small.size() > big.size()) {
        throw ShapeError(
            std::string(what) + ": cannot broadcast " + shapeText(small) + " to " + shapeText(big));
    }
    std::vector<int64_t> strides(big.size(), 0);
    int64_t stride     = 1;
    const size_t shift = big.size() - small.size();
    for (size_t d = small.size(); d-- > 0;) {
        const int64_t extent = small[d];
        if (extent != 1 && extent != big[d + shift]) {
            throw ShapeError(
                std::string(what) + ": cannot broadcast " + shapeText(small) + " to " +
                shapeText(big));
        }
        strides[d + shift] = extent == 1 ? 0 : stride;
        stride *= extent;
    }
    // The same ambiguity read the other way: a rank-1 operand that fits more than one axis of the
    // target shape does not say which axis it is spread along, and the shape check alone cannot
    // tell -- `[10, 20]` spread over `[2, 2, 2]` fills the last axis by the suffix reading and the
    // middle one by another. A longer operand keeps the suffix reading, and the other reading stays
    // a limitation until the axis goes into the call. The judgement is `shape_rules.h`'s, shared
    // with `sum_to`'s declaration, so the kernel and the declaration cannot drift apart.
    if (const std::string fits = ambiguousRankOneAxes(small, big); !fits.empty()) {
        throw ShapeError(
            std::string(what) + ": the operand " + shapeText(small) + " fits axes " + fits +
            " and does not say which one; a rank-1 operand that fits more than "
            "one axis is refused");
    }
    return strides;
}

/// Calls fn(bigIndex, smallIndex) for every element of `big`, where smallIndex is the element
/// of the broadcast operand it reads.
template <typename Fn>
void forEachBroadcast(std::span<const int64_t> big, const std::vector<int64_t> &strides, Fn &&fn) {
    const size_t rank = big.size();
    const uint64_t n  = numelOf(big);
    std::vector<int64_t> counter(rank, 0);
    int64_t small = 0;
    for (uint64_t i = 0; i < n; ++i) {
        fn(i, small);
        for (size_t d = rank; d-- > 0;) {
            if (++counter[d] < big[d]) {
                small += strides[d];
                break;
            }
            small -= strides[d] * (big[d] - 1);
            counter[d] = 0;
        }
    }
}

/// The axes of a broadcast as three contiguous runs in memory: the kept axes before the reduced
/// block, the reduced block itself, and the kept axes after it (`outer`, `reduced`, `inner`, in
/// the order the input is laid out).  The input is then a sequence of `outer * reduced`
/// contiguous runs of `inner` elements, and every output element owns `reduced` of those -- one
/// run when `inner > 1`, one contiguous block when `inner == 1` -- so `sum_to` and
/// `broadcast_to` touch whole runs instead of walking every element through an odometer of rank
/// counters.  A decomposition that would not describe the memory layout is refused, and the
/// caller keeps the general index walk.
struct BroadcastRuns {
    int64_t outer   = 1;
    int64_t reduced = 1;
    int64_t inner   = 1;
};

std::optional<BroadcastRuns>
broadcastRuns(std::span<const int64_t> big, const std::vector<int64_t> &strides, int64_t numel) {
    // An empty tensor has no element to read, so there is no run to describe and the divisions
    // below have no operand: an axis of extent 0 enters the inner run through its stride and makes
    // `inner` zero, and `numel` is zero with it, so the ratio that closes this function would be
    // 0/0.  The general walk visits no element and produces the empty result the operator already
    // answers with.
    if (numel == 0) {
        return std::nullopt;
    }
    BroadcastRuns runs;
    size_t d = big.size();
    // The kept axes after the reduced block, innermost first. `strides[d - 1] != 0` says the axis
    // is kept, and it is the number of elements `big` still has after that axis, which is exactly
    // `inner` once the axes below it are in the run -- that equality is what makes the axes one
    // contiguous region.
    bool contiguousInner = true;
    while (d > 0 && (big[d - 1] == 1 || strides[d - 1] == runs.inner)) {
        // A size-1 axis adds nothing to `inner`, but only a broadcast one (stride 0) is free of
        // the run: any other size-1 axis observes the extent of the input axis below it, so its
        // stride is the run's.  Taking one at another stride sums a block of the wrong length from
        // the wrong offset -- `[3, 1, 256]` summed to `[1, 1, 256]` is exactly that axis.
        contiguousInner &= big[d - 1] == 1 || strides[d - 1] == runs.inner;
        if (big[d - 1] == 1 && strides[d - 1] != 0 && strides[d - 1] != runs.inner) {
            contiguousInner = false;
        }
        runs.inner *= big[d - 1];
        --d;
    }
    // A kept axis *below* a reduced one is not part of the inner run however its stride lines up:
    // the reduced axis above it has stride 0, which is a hole. Without this the walk reads that 0
    // as "not the next inner axis", stops the inner run one axis early, and then sums a block of
    // the wrong length from the wrong offset -- the `[4, 2, 3, 4]` to `[4, 2, 1, 4]` case of the
    // declaration evaluator is that shape (a kept axis between two broadcast ones).
    if (d > 0 && !(big[d - 1] == 1 || strides[d - 1] == 0)) {
        contiguousInner = false;
    }
    // The reduced block: wide in `big`, broadcast in `small`.
    while (d > 0 && (big[d - 1] == 1 || strides[d - 1] == 0)) {
        runs.reduced *= big[d - 1];
        --d;
    }
    if (!contiguousInner) {
        return std::nullopt;
    }
    // The kept axes before it: every one of them is a lane the index walk visits, and the walk is
    // built from `big` and these strides.  An outer axis the operand really has (extent > 1, with
    // a stride of its own) sits between the runs of the lanes below it, so those lanes' reads are
    // not the runs the walk computes: refused, and the index walk runs instead.
    while (d > 0) {
        if (big[d - 1] != 1 && strides[d - 1] != 0) {
            return std::nullopt;
        }
        runs.outer *= big[d - 1];
        --d;
    }
    // Every element of the input is read exactly once, one read per (lane, reduced index).  A
    // broadcast axis observes the extent of the input axis it came from, so the reduced axes must
    // account for `numel / (outer * inner)` elements and no more.  Without this the walk below
    // reads past the input: a `[512, 1]` summed to `[512, 256]` -- a reversed broadcast, which
    // the operator allows -- has both axes at stride 0, and this decomposition would read that as
    // 512 reduced elements over 256 lanes of one element each.
    if (runs.reduced != numel / (runs.outer * runs.inner)) {
        return std::nullopt;
    }
    return runs;
}

/// One arm of `sumTo`, for the element type `Code`: the input is read at that type, every
/// addition is done in that type, and the answer is that type. `Code` is the arm's name, so
/// nothing here reads the element type at run time (the per-element-type executors of the array
/// reductions are the same shape). The decomposition into runs is the same for both arms; only
/// the width of `in`, `acc` and the accumulator moves with `Code`.
template <TypeCode Code>
Array *sumToArm(const Array *src, std::span<const int64_t> shape, mm::IAllocator &allocator) {
    using T            = SumElement<Code>;
    const auto strides = broadcastStrides(shape, src->shapeSpan(), "sum_to");
    Array *out         = createTensor(Code, shape, allocator, true);
    const T *in        = src->dataAs<T>();
    T *acc             = out->dataAs<T>();
    const auto big     = src->shapeSpan();
    // Both shapes the step issues are three runs: the bias and gain gradients reduce leading axes
    // ([512, 256] to [256], 512 inputs per output element) and the RMSNorm denominator's gradient
    // reduces the trailing one ([512, 256] to [512, 1], 256 contiguous inputs per output).  Each
    // output's contributions are added in the order the index walk visits them, into one
    // accumulator of the input's element type, so this is the reduction the declaration folds and
    // the walk below computes -- the accumulation type does not move with the decomposition.
    // What it does not do is walk 131072 elements through a rank-2 odometer.
    if (const auto runs = broadcastRuns(big, strides, static_cast<int64_t>(src->numel()))) {
        const int64_t lanes = runs->outer * runs->inner;
        // One unit is one element of the input, whichever branch runs: a lane's `reduced`
        // contributions plus, when the run is a gather, the span of outputs it feeds.
        const int64_t grain = std::max<int64_t>(
            1, grainForWork(kNsPerFloat * 2.0) / std::max<int64_t>(runs->reduced * runs->inner, 1));
        if (runs->inner == 1) {
            // One output element owns one contiguous run of the input, and its additions are a
            // dependent chain -- one accumulator, in index order, is the declared reduction.
            parallelFor(lanes, grain, [&](int64_t begin, int64_t end) {
                for (int64_t lane = begin; lane < end; ++lane) {
                    const T *row = in + lane * runs->reduced;
                    T sum        = T(0);
                    for (int64_t r = 0; r < runs->reduced; ++r) {
                        sum += row[r];
                    }
                    acc[lane] = sum;
                }
            });
            return out;
        }
        // The reduced axes are the outermost of the input, so this is a gather: a run of `inner`
        // consecutive inputs belongs to `inner` consecutive outputs.  The run is the vector loop
        // and each output still adds its contributions in ascending order of the reduced index,
        // which is the order the index walk visits them.
        parallelFor(lanes, grain, [&](int64_t begin, int64_t end) {
            for (int64_t lane = begin; lane < end;) {
                const int64_t block = lane / runs->inner;
                const int64_t first = lane % runs->inner;
                const int64_t stop  = std::min(end, (block + 1) * runs->inner);
                T *held             = acc + block * runs->inner + first;
                const T *plane      = in + (block * runs->reduced) * runs->inner + first;
                for (int64_t r = 0; r < runs->reduced; ++r) {
                    const T *row = plane + r * runs->inner;
                    for (int64_t k = 0; k < stop - first; ++k) {
                        held[k] += row[k];
                    }
                }
                lane = stop;
            }
        });
        return out;
    }
    // Interleaved: a kept axis between two reduced ones, so no run is contiguous. Kept for the
    // shapes no run describes. The accumulator is the output element itself, so its width is the
    // arm's type as well.
    forEachBroadcast(big, strides, [&](uint64_t i, int64_t j) { acc[j] += in[i]; });
    return out;
}

} // namespace

/// The target of a leading-axis reduction, checked: `at` is a **suffix** of `shape`.
///
/// This is the one thing that is testable, so it is checked and named here rather than left to
/// the stride walk: a target that is *longer* than the tensor, or that asks for an extent the
/// tensor does not have at that position, is a fault and not a number. An axis the target states as
/// 1 against a longer one is still a reduction -- the adjoint of a broadcast that handed one
/// element along that lane (design principles 7.4: the extent-1 lane is a broadcast axis) -- so it
/// is admitted; what is refused is the *other* direction, spreading `t` over lanes it never had,
/// which is `broadcast_like`'s job and is not a reduction at all.
///
/// The sentence names both sides and the position, because a reader who wrote the target has to
/// know whether the tensor or the target is the one to change.
void requireSuffixTarget(
    std::span<const int64_t> at, std::span<const int64_t> shape, const char *what) {
    const std::string head =
        std::string(what) + ": the target extents " + shapeText(at) + " are not a suffix of the " +
        "tensor's shape " + shapeText(shape);
    if (at.size() > shape.size()) {
        throw ShapeError(
            head + ": the target states " + std::to_string(at.size()) + " axes and the tensor " +
            std::to_string(shape.size()));
    }
    const size_t shift = shape.size() - at.size();
    for (size_t i = 0; i < at.size(); ++i) {
        const int64_t want = at[i];
        const int64_t have = shape[i + shift];
        if (want == have || want == 1) {
            continue;
        }
        throw ShapeError(
            head + ": position " + std::to_string(i + shift) + " is " + std::to_string(want) +
            " where the tensor has " + std::to_string(have));
    }
    // A rank-1 target on a rank-2 value means the last axis, which is the channel axis there; from
    // rank 3 on the last axis is no longer the channel axis, so a rank-1 target that fits more than
    // one axis is refused. `[2]` on `[2, 2, 2]` sums the last axis by the suffix reading and the
    // middle one by another, and both are shapes the tensor has: the numbers differ, so the
    // ambiguity is refused by name instead of answered with the last axis alone. A longer target
    // keeps the suffix reading: `[2, 2]` on `[2, 2, 2]` is the trailing block, and the other
    // reading stays a limitation until the axis goes into the call. The judgement is
    // `shape_rules.h`'s, shared with the declaration, so the two cannot drift apart.
    if (const std::string fits = ambiguousRankOneAxes(at, shape); !fits.empty()) {
        throw ShapeError(
            std::string(what) + ": the target extents " + shapeText(at) + " fit axes " + fits +
            " of the tensor's shape " + shapeText(shape) +
            " and do not say which one; a rank-1 target that fits more than one "
            "axis is refused");
    }
}

/// Sum of `g` over its leading axes down to the extents `shape`, which must be a suffix of `g`'s.
///
/// The length is the caller's: since `sum_to` takes its target as an `int[]` (the twin of the
/// tensors it reduces), the extents are a runtime value and the operator never reads a shape off
/// another value of the program. What it still does not do is spread: it is a leading-axis
/// reduction, and the axes it removes are the ones `g` has in front of `shape`'s (plus the ones the
/// target states as 1). `requireSuffixTarget` refuses the rest by name.
///
/// Accumulation type: the input's element type, and one arm per admitted type (f32 and f64). An
/// f32 gradient is added as f32 from +0 and answers f32, exactly as before; an f64 gradient is
/// added as f64 from +0 and answers f64 in one rounding. The accumulator is never narrower than
/// the values it adds (design principles 8.3; the rule states the one-rounding rule for the
/// reductions that return their input's element type, and this is one of them), and the width is
/// named by the declaration rather than read at run time: `sumToArm<Float32>` is instantiated as
/// the f32 arm and `sumToArm<Float64>` as the f64 arm, and no code inside either one asks what the
/// element type is.
Tensor sumTo(const Array *g, std::span<const int64_t> shape, mm::IAllocator &allocator) {
    const auto big = g->shapeSpan();
    if (big.size() == shape.size() && std::equal(shape.begin(), shape.end(), big.begin())) {
        // Equal shapes: no leading axis to remove and no extent-1 lane, so the input is the answer
        // (the kernel the gradient path relies on to stay bit-for-bit). It is a new owner of the
        // same array, not a borrowed pointer.
        return Tensor::share(g);
    }
    requireSuffixTarget(shape, big, "sum_to");
    Tensor srcOwner  = asFloat(g, allocator);
    const Array *src = srcOwner.get();
    if (src->dtype() == TypeCode::Float64) {
        return Tensor(sumToArm<TypeCode::Float64>(src, shape, allocator));
    }
    return Tensor(sumToArm<TypeCode::Float32>(src, shape, allocator));
}

/// A pure layout op: every element type is copied as it is, so a bool or int64 tensor broadcasts
/// without being converted (the element it is written with is the element it keeps).
Tensor broadcastTo(const Array *t, std::span<const int64_t> shape, mm::IAllocator &allocator) {
    const auto strides = broadcastStrides(t->shapeSpan(), shape, "broadcast");
    Array *out         = createTensor(t->dtype(), shape, allocator);
    dispatchDType(t->dtype(), [&]<typename T>() {
        const T *in = t->dataAs<T>();
        T *dst      = out->dataAs<T>();
        // The same three runs as `sum_to` (see BroadcastRuns), read the other way: the reduction
        // that shaped the gradient wrote one contiguous run per output element, and this writes
        // that run back.  `inner == 1` is the reduction axis and becomes a fill of `reduced`
        // contiguous elements; otherwise each run of `inner` elements is copied `reduced` times.
        // An expand of a reduction along the trailing axis -- the mean and sum VJPs of the step --
        // is the first case: 256 floats written per source element, in one vectorizable loop,
        // instead of 256 odometer steps of the rank-2 counter.
        if (const auto runs = broadcastRuns(shape, strides, static_cast<int64_t>(t->numel()))) {
            if (runs->inner == 1) {
                const int64_t grain =
                    std::max<int64_t>(1, grainForWork(kNsPerFloat * runs->reduced));
                parallelFor(runs->outer, grain, [&](int64_t begin, int64_t end) {
                    for (int64_t lane = begin; lane < end; ++lane) {
                        T *run       = dst + lane * runs->reduced;
                        const T held = in[lane];
                        for (int64_t r = 0; r < runs->reduced; ++r) {
                            run[r] = held;
                        }
                    }
                });
            } else {
                // One contiguous run of `inner` elements per outer position, `reduced` times.
                const int64_t grain = std::max<int64_t>(
                    1, grainForWork(kNsPerFloat * runs->inner * runs->reduced));
                parallelFor(runs->outer, grain, [&](int64_t begin, int64_t end) {
                    for (int64_t o = begin; o < end; ++o) {
                        const T *source = in + o * runs->inner;
                        T *run          = dst + o * runs->reduced * runs->inner;
                        for (int64_t r = 0; r < runs->reduced; ++r) {
                            std::memcpy(run + r * runs->inner, source,
                                        sizeof(T) * static_cast<size_t>(runs->inner));
                        }
                    }
                });
            }
            return;
        }
        forEachBroadcast(shape, strides, [&](uint64_t i, int64_t j) { dst[i] = in[j]; });
    });
    return Tensor(out);
}

Tensor
fill(double value, TypeCode dtype, std::span<const int64_t> shape, mm::IAllocator &allocator) {
    return full(dtype, shape, value, allocator);
}

Tensor expandAxis(
    const Array *g, std::span<const int64_t> shape, int64_t axis, bool keepDims,
    mm::IAllocator &allocator) {
    const auto rank = static_cast<size_t>(shape.size());
    const auto a    = camel::core::rtdata::requireAxis(
        axis,
        rank,
        [&](const std::string &why) { throw std::invalid_argument(why); },
        camel::core::rtdata::axisInputShape(shape));
    Shape reduced(shape.begin(), shape.end());
    reduced[static_cast<size_t>(a)] = 1;
    Tensor reshaped;
    if (!keepDims) {
        reshaped = reshape(g, reduced, allocator);
    }
    const Array *kept = keepDims ? g : reshaped.get();
    return broadcastTo(kept, shape, allocator);
}

namespace {

/// Serial cost of one element of the fused GELU gradient, as a multiple of one element of a plain
/// float pass (parallel.h, kNsPerFloat). It is an estimate for sizing the chunk, not a measurement
/// per call: this pass reads two arrays, writes one and evaluates a tangent, and the isolated probe
/// puts one element of it at 1.61 ns against 0.16 for a multiply over the same 262144 elements
/// (test/cases/tools/perf/step_budget.py, one thread) -- about ten plain passes. Eight is the
/// smaller end of that order, so a chunk has to be worth the split and the chunks stay large enough
/// that their tails are not worth counting.
constexpr double kNsPerGeluGradElement = 8.0 * kNsPerFloat;

/// The unit that computes the gradient on this CPU, chosen once (the check the other per-ISA
/// kernels use). An element is independent of its neighbours and nothing here is a sum, so the unit
/// decides how many elements one instruction handles and nothing else; both units round the
/// polynomial and the slope as written (gradient_loops.inl), and the tangent is `vmath::tanh`,
/// which is where, and the only place where, the two can part.
detail::GeluGradFn geluGradUnit() {
    static const detail::GeluGradFn unit = [] {
#if defined(CAMEL_TENSOR_HAS_AVX2_UNIT)
        if (cpuFeatures().avx2Fma) {
            return &detail::geluGradAvx2;
        }
#endif
        return &detail::geluGradGeneric;
    }();
    return unit;
}

/// One arm of `geluGrad`, for the element type `Code`: `dy * gelu'(x)`, written at that width. The
/// arm is the one value's element type, and nothing inside it asks what that type is: `Code` names
/// it, exactly as `sumToArm` names its accumulation width. The f32 arm is the fused unit below and
/// its bits are the ones the pinned case records (test/cases/modules/tensor/gelu_grad_bits.cml);
/// the f64 arm is the same expression at double width with the standard tangent, because
/// `vmath::tanh` is the f32 one and there is no per-ISA unit to choose between at that width.
template <TypeCode Code>
Array *geluGradArm(const Array *xs, const Array *gs, mm::IAllocator &allocator) {
    using T         = SumElement<Code>;
    const int64_t n = static_cast<int64_t>(xs->numel());
    Array *out      = createTensor(Code, xs->shapeSpan(), allocator);
    const T *px     = xs->dataAs<T>();
    const T *pg     = gs->dataAs<T>();
    T *po           = out->dataAs<T>();
    if constexpr (Code == TypeCode::Float32) {
        // One pass: the input and the incoming gradient are read once each, the result is written
        // once, and nothing holds the polynomial or its tangent (gradient_loops.inl).
        const detail::GeluGradFn run = geluGradUnit();
        parallelFor(n, grainForWork(kNsPerGeluGradElement), [&](int64_t begin, int64_t end) {
            run(px + begin, pg + begin, po + begin, end - begin);
        });
    } else {
        constexpr double kScale = 0.7978845608028654; // sqrt(2 / pi)
        constexpr double kCubic = 0.044715;
        parallelFor(n, grainForWork(kNsPerGeluGradElement), [&](int64_t begin, int64_t end) {
            for (int64_t i = begin; i < end; ++i) {
                const double v     = static_cast<double>(px[i]);
                const double u     = kScale * (v + kCubic * v * v * v);
                const double t     = std::tanh(u);
                const double slope = 0.5 * (1.0 + t) +
                                     0.5 * v * (1.0 - t * t) * kScale *
                                         (1.0 + 3.0 * kCubic * v * v);
                po[i] = static_cast<T>(static_cast<double>(pg[i]) * slope);
            }
        });
    }
    return out;
}

/// The same shape for `erfGrad`: `dy * 2 / sqrt(pi) * exp(-x^2)` at the width `Code` names. The f32
/// arm is unchanged bit for bit -- the same `kScale` literal, the same `float` tangent and `float`
/// product order it had when this was one f32 loop.
template <TypeCode Code>
Array *erfGradArm(const Array *xs, const Array *gs, mm::IAllocator &allocator) {
    using T            = SumElement<Code>;
    Array *out         = createTensor(Code, xs->shapeSpan(), allocator);
    const T *px        = xs->dataAs<T>();
    const T *pg        = gs->dataAs<T>();
    T *po              = out->dataAs<T>();
    constexpr T kScale = static_cast<T>(1.1283791670955126); // 2 / sqrt(pi)
    for (uint64_t i = 0; i < xs->numel(); ++i) {
        po[i] = pg[i] * kScale * std::exp(-px[i] * px[i]);
    }
    return out;
}

} // namespace

Tensor geluGrad(const Array *x, const Array *dy, mm::IAllocator &allocator) {
    Tensor xsOwner  = asFloat(x, allocator);
    Tensor gsOwner  = asFloat(dy, allocator);
    const Array *xs = xsOwner.get();
    const Array *gs = gsOwner.get();
    if (!xs->sameShape(gs)) {
        throw ShapeError("gelu gradient: dy shape differs from the input");
    }
    // A gradient is the width of the value it belongs to (design principles 12.1), and the
    // operator's signature is `::<T>(x: T[..], dy: T[..])`: a second operand at another width is
    // refused here rather than read through the first one's width, which is what answered with a
    // number nobody computed. This kernel and `erfGrad` write the input's element type: writing
    // `f32` whatever the input is stores an `f64` model's gradient as `f32` behind a `f64`-typed
    // view, and what is read past the written bytes is whatever holds them (a denormal of order
    // 1e-314, a different one per run).
    if (gs->dtype() != xs->dtype()) {
        refuseTensorElementType("gelu gradient", gs, {xs->dtype()});
    }
    return Tensor(
        xs->dtype() == TypeCode::Float64 ? geluGradArm<TypeCode::Float64>(xs, gs, allocator)
                                         : geluGradArm<TypeCode::Float32>(xs, gs, allocator));
}

Tensor erfGrad(const Array *x, const Array *dy, mm::IAllocator &allocator) {
    Tensor xsOwner  = asFloat(x, allocator);
    Tensor gsOwner  = asFloat(dy, allocator);
    const Array *xs = xsOwner.get();
    const Array *gs = gsOwner.get();
    if (!xs->sameShape(gs)) {
        throw ShapeError("erf gradient: dy shape differs from the input");
    }
    if (gs->dtype() != xs->dtype()) {
        refuseTensorElementType("erf gradient", gs, {xs->dtype()});
    }
    return Tensor(
        xs->dtype() == TypeCode::Float64 ? erfGradArm<TypeCode::Float64>(xs, gs, allocator)
                                         : erfGradArm<TypeCode::Float32>(xs, gs, allocator));
}

namespace {

/// The element type the gradient is written in is the input's, not `f32`: the answer is stored in
/// an element of the input's type, so the normalization gradient of an `f64` model comes back `f64`
/// and the next `matmul_grad_lhs` takes the pair. The arithmetic below already accumulates in
/// `double`; only the element the answer is stored in follows the input, which is the same rule
/// `sumToArm` beside it follows (`SumElement<Code>`).
template <TypeCode Code>
Array *layerNormGradArm(
    const Array *xs, const Array *ws, const Array *gs, double eps, LayerNormGrad which,
    mm::IAllocator &allocator) {
    using Real        = SumElement<Code>;
    const auto width  = static_cast<int64_t>(ws->numel());
    const auto rows   = static_cast<int64_t>(xs->numel()) / std::max<int64_t>(width, 1);
    const Real *px    = xs->dataAs<Real>();
    const Real *pw    = ws->dataAs<Real>();
    const Real *pg    = gs->dataAs<Real>();

    if (which == LayerNormGrad::Input) {
        Array *out = createTensor(Code, xs->shapeSpan(), allocator);
        Real *po   = out->dataAs<Real>();
        parallelFor(rows, 16, [&](int64_t begin, int64_t end) {
            for (int64_t r = begin; r < end; ++r) {
                const Real *row = px + r * width;
                const Real *g   = pg + r * width;
                double mean = 0.0, var = 0.0;
                for (int64_t k = 0; k < width; ++k) {
                    mean += row[k];
                }
                mean /= static_cast<double>(width);
                for (int64_t k = 0; k < width; ++k) {
                    const double d = row[k] - mean;
                    var += d * d;
                }
                var /= static_cast<double>(width);
                const double inv = 1.0 / std::sqrt(var + eps);
                // dx = inv * (h - mean(h) - xhat * mean(h * xhat)), h = dy * gamma.
                double sumH = 0.0, sumHX = 0.0;
                for (int64_t k = 0; k < width; ++k) {
                    const double h = static_cast<double>(g[k]) * pw[k];
                    sumH += h;
                    sumHX += h * (row[k] - mean) * inv;
                }
                const double meanH  = sumH / static_cast<double>(width);
                const double meanHX = sumHX / static_cast<double>(width);
                Real *o             = po + r * width;
                for (int64_t k = 0; k < width; ++k) {
                    const double h    = static_cast<double>(g[k]) * pw[k];
                    const double xhat = (row[k] - mean) * inv;
                    o[k]              = static_cast<Real>(inv * (h - meanH - xhat * meanHX));
                }
            }
        });
        return out;
    }

    Array *out = createTensor(Code, ws->shapeSpan(), allocator, true);
    Real *po   = out->dataAs<Real>();
    std::vector<double> acc(static_cast<size_t>(width), 0.0);
    for (int64_t r = 0; r < rows; ++r) {
        const Real *row = px + r * width;
        const Real *g   = pg + r * width;
        if (which == LayerNormGrad::Beta) {
            for (int64_t k = 0; k < width; ++k) {
                acc[static_cast<size_t>(k)] += g[k];
            }
            continue;
        }
        double mean = 0.0, var = 0.0;
        for (int64_t k = 0; k < width; ++k) {
            mean += row[k];
        }
        mean /= static_cast<double>(width);
        for (int64_t k = 0; k < width; ++k) {
            const double d = row[k] - mean;
            var += d * d;
        }
        var /= static_cast<double>(width);
        const double inv = 1.0 / std::sqrt(var + eps);
        for (int64_t k = 0; k < width; ++k) {
            acc[static_cast<size_t>(k)] += static_cast<double>(g[k]) * (row[k] - mean) * inv;
        }
    }
    for (int64_t k = 0; k < width; ++k) {
        po[k] = static_cast<Real>(acc[static_cast<size_t>(k)]);
    }
    return out;
}

} // namespace

Tensor layerNormGrad(
    const Array *x, const Array *gamma, const Array *dy, double eps, LayerNormGrad which,
    mm::IAllocator &allocator) {
    Tensor xsOwner  = asFloat(x, allocator);
    Tensor wsOwner  = asFloat(gamma, allocator);
    Tensor gsOwner  = asFloat(dy, allocator);
    const Array *xs = xsOwner.get();
    const Array *ws = wsOwner.get();
    const Array *gs = gsOwner.get();
    if (!xs->sameShape(gs)) {
        throw ShapeError("layer_norm gradient: dy shape differs from the input");
    }
    if (ws->numel() > xs->numel()) {
        throw ShapeError("layer_norm gradient: gamma has more elements than the input");
    }
    // All three operands are one element type, and the arm below is that type: a `dy` or a `gamma`
    // of another width is refused instead of being read through the input's width. The answers are
    // written at the input's type, which is what the operator states (layerNormGradInfer); stating
    // `f32` there while the kernel wrote the input's width is what put the gradient of an `f64` model
    // behind a type of half its width, so reading it ran past the bytes that were written.
    if (gs->dtype() != xs->dtype()) {
        refuseTensorElementType("layer_norm gradient", gs, {xs->dtype()});
    }
    if (ws->dtype() != xs->dtype()) {
        refuseTensorElementType("layer_norm gradient", ws, {xs->dtype()});
    }
    return Tensor(
        xs->dtype() == TypeCode::Float64
            ? layerNormGradArm<TypeCode::Float64>(xs, ws, gs, eps, which, allocator)
            : layerNormGradArm<TypeCode::Float32>(xs, ws, gs, eps, which, allocator));
}

namespace {

/// Operands of matmul viewed as matrices: vectors get the unit axis matmul gives them, and dy
/// gets it back.
struct MatmulView {
    const Array *lhs = nullptr;
    const Array *rhs = nullptr;
    const Array *dy  = nullptr;
    Tensor lhsOwner;
    Tensor rhsOwner;
    Tensor dyOwner;
};

MatmulView matrixView(
    const Array *dy, const Array *lhs, const Array *rhs,
    mm::IAllocator &allocator) {
    MatmulView view;
    view.lhsOwner = asFloat(lhs, allocator);
    view.rhsOwner = asFloat(rhs, allocator);
    view.dyOwner  = asFloat(dy, allocator);
    view.lhs      = view.lhsOwner.get();
    view.rhs      = view.rhsOwner.get();
    view.dy       = view.dyOwner.get();
    Shape dyShape = view.dy->shapeVector();
    if (lhs->rank() == 1) {
        view.lhsOwner = reshape(view.lhs, Shape{1, lhs->dim(0)}, allocator);
        view.lhs      = view.lhsOwner.get();
        dyShape.insert(dyShape.end() - (rhs->rank() == 1 ? 0 : 1), 1);
    }
    if (rhs->rank() == 1) {
        view.rhsOwner = reshape(view.rhs, Shape{rhs->dim(0), 1}, allocator);
        view.rhs      = view.rhsOwner.get();
        dyShape.push_back(1);
    }
    view.dyOwner = reshape(view.dy, dyShape, allocator);
    view.dy      = view.dyOwner.get();
    return view;
}

} // namespace

namespace {

enum class MatmulOperand { Lhs, Rhs };

/// The gradient of a float matmul operand as GEMMs over the operands' storage (sgemm reads the
/// transposes in place), or nullptr for shapes this does not cover: vectors and broadcast batches.
///   rhs a matrix:        lhs viewed as [M, K] with M the product of its leading axes; one GEMM.
///   equal batch shapes:  one GEMM per batch matrix.
Tensor matmulGradGemm(
    MatmulOperand which, const Array *dy, const Array *lhs, const Array *rhs, bool useLibrary,
    mm::IAllocator &allocator) {
    if (lhs->dtype() != TypeCode::Float32 || rhs->dtype() != TypeCode::Float32 ||
        dy->dtype() != TypeCode::Float32 || lhs->rank() < 2 || rhs->rank() < 2) {
        return Tensor();
    }
    const size_t lr = lhs->rank(), rr = rhs->rank();
    const int64_t K = lhs->dim(lr - 1), N = rhs->dim(rr - 1);
    int64_t batches = 1, M = lhs->dim(lr - 2);
    if (rr == 2) {
        M = static_cast<int64_t>(lhs->numel()) / std::max<int64_t>(K, 1);
    } else {
        if (lr != rr || !std::equal(
                            lhs->shapeSpan().begin(),
                            lhs->shapeSpan().end() - 2,
                            rhs->shapeSpan().begin())) {
            return Tensor();
        }
        batches = static_cast<int64_t>(numelOf(lhs->shapeSpan().first(lr - 2)));
    }
    if (static_cast<int64_t>(dy->numel()) != batches * M * N) {
        throw ShapeError("matmul gradient: dy shape does not match the product");
    }
    const float *a = lhs->dataAs<float>(), *b = rhs->dataAs<float>(), *g = dy->dataAs<float>();
    const bool forLhs = which == MatmulOperand::Lhs;
    Array *out =
        createTensor(TypeCode::Float32, (forLhs ? lhs : rhs)->shapeSpan(), allocator);
    float *o            = out->dataAs<float>();
    const int64_t aSize = M * K, bSize = K * N, gSize = M * N;
    using GemmFn = void (*)(
        bool, bool, int64_t, int64_t, int64_t, float, const float *, int64_t, const float *,
        int64_t, float, float *, int64_t);
    const GemmFn gemm = useLibrary ? &sgemmLibrary : &sgemm;
    parallelFor(batches, 1, [&](int64_t begin, int64_t end) {
        for (int64_t i = begin; i < end; ++i) {
            if (forLhs) { // dA = dY @ B^T : [M, K]
                gemm(
                    false,
                    true,
                    M,
                    K,
                    N,
                    1.0f,
                    g + i * gSize,
                    N,
                    b + i * bSize,
                    N,
                    0.0f,
                    o + i * aSize,
                    K);
            } else { // dB = A^T @ dY : [K, N]
                gemm(
                    true,
                    false,
                    K,
                    N,
                    M,
                    1.0f,
                    a + i * aSize,
                    K,
                    g + i * gSize,
                    N,
                    0.0f,
                    o + i * bSize,
                    N);
            }
        }
    });
    return Tensor(out);
}

} // namespace

Tensor matmulGradLhs(
    const Array *dy, const Array *lhs, const Array *rhs, bool useLibrary,
    mm::IAllocator &allocator) {
    Tensor g = matmulGradGemm(MatmulOperand::Lhs, dy, lhs, rhs, useLibrary, allocator);
    if (g.get() != nullptr) {
        return g;
    }
    const MatmulView v = matrixView(dy, lhs, rhs, allocator);
    Tensor transposed  = transposeLast2(v.rhs, allocator);
    Tensor product     = matmul(v.dy, transposed.get(), allocator);
    Tensor sum         = sumTo(product.get(), v.lhs->shapeSpan(), allocator);
    return reshape(sum.get(), lhs->shapeSpan(), allocator);
}

Tensor matmulGradRhs(
    const Array *dy, const Array *lhs, const Array *rhs, bool useLibrary,
    mm::IAllocator &allocator) {
    Tensor g = matmulGradGemm(MatmulOperand::Rhs, dy, lhs, rhs, useLibrary, allocator);
    if (g.get() != nullptr) {
        return g;
    }
    const MatmulView v = matrixView(dy, lhs, rhs, allocator);
    Tensor transposed  = transposeLast2(v.lhs, allocator);
    Tensor product     = matmul(transposed.get(), v.dy, allocator);
    Tensor sum         = sumTo(product.get(), v.rhs->shapeSpan(), allocator);
    return reshape(sum.get(), rhs->shapeSpan(), allocator);
}

} // namespace camel::tensor::kernels
