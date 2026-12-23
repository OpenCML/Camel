// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Spatial kernels on NCHW tensors of one element type: 2-D convolution
 * (forward and the three gradients), max/average pooling (forward and
 * gradient), and batch normalization in both its inference and its training
 * mode.
 *
 * Every kernel here is instantiated for f32 and for f64, and computes in the
 * element type its tensors state: a call whose tensors state two element types
 * is refused rather than converted (there is no implicit conversion between
 * numeric types, design principles 5.1), and so is an element type these
 * kernels have no instance for (an integer, a bool, a bf16 or an f16).
 *
 * Convolution is cross-correlation (no kernel flip) implemented as
 * im2col + GEMM: each image is unfolded into a [C*KH*KW, OH*OW] column
 * matrix and multiplied by the [O, C*KH*KW] kernel matrix. Gradients reuse
 * the same unfolding (col2im scatters input gradients back).
 */

#pragma once

#include "../tensor.h"

namespace camel::tensor::kernels {

struct Window2d {
    int64_t kernelH = 1, kernelW = 1;
    int64_t strideH = 1, strideW = 1;
    int64_t padH = 0, padW = 0;

    /// Output extent along H (outH) or W (outW) for an input extent `in`.
    int64_t outH(int64_t in) const { return (in + 2 * padH - kernelH) / strideH + 1; }
    int64_t outW(int64_t in) const { return (in + 2 * padW - kernelW) / strideW + 1; }
};

/// Output shape [N, O, OH, OW] of conv2d. Validates ranks, channels, and window fit.
Shape conv2dShape(
    std::span<const int64_t> input, std::span<const int64_t> kernel, int64_t stride,
    int64_t padding);

/// y = conv2d(x, w) + b. `bias` may be null.
Tensor conv2d(
    const Array *input, const Array *kernel, const Array *bias, int64_t stride, int64_t padding,
    mm::IAllocator &allocator);

/// dL/dx given dL/dy.
Tensor conv2dInputGrad(
    const Array *input, const Array *kernel, const Array *dy, int64_t stride, int64_t padding,
    mm::IAllocator &allocator);

/// dL/dw given dL/dy.
Tensor conv2dKernelGrad(
    const Array *input, const Array *kernel, const Array *dy, int64_t stride, int64_t padding,
    mm::IAllocator &allocator);

/// dL/db given dL/dy: sum over N, OH, OW.
Tensor conv2dBiasGrad(const Array *dy, mm::IAllocator &allocator);

/// The three gradients with the missing operand's extents **derived** from the operands the
/// gradient reads. `conv2dInputGradIn` and `conv2dKernelGradIn` never read the values of the
/// operand they are the gradient of -- only the shape of the tensor they hand back -- so the shape
/// is the whole of what is wanted, and the two tensors that are read state it:
///
///   * the kernel gives the channels and the window, `dy` the batch and the output size, and
///     `H = (OH - 1) * stride + KH - 2 * padding`, which is `conv2dShape` inverted;
///   * the input and `dy` give the kernel's window the same way.
///
/// They exist for a reverse rule of `conv2d`, which is handed the cotangent of one operand and no
/// value of it (`src/stdlib/rulesets/transpose.cml#conv2d_t`), and the derived extents are checked
/// against `dy` by the same `geometry` + `requireDy` the unstated entry points run, so a derivation
/// that disagrees with the tensors throws instead of answering a wrong-shaped gradient.
Tensor conv2dInputGradShaped(
    const Array *kernel, const Array *dy, int64_t stride, int64_t padding,
    mm::IAllocator &allocator);

Tensor conv2dKernelGradShaped(
    const Array *input, const Array *dy, int64_t stride, int64_t padding,
    mm::IAllocator &allocator);

/// `conv2dBiasGrad`, whose answer `[O]` is the channels of `dy` alone: named beside the two above
/// so that a rule answers its three cotangents in one spelling.
Tensor conv2dBiasGradShaped(const Array *dy, mm::IAllocator &allocator);

enum class PoolKind { Max, Average };

/// Output shape [N, C, OH, OW] of pooling.
Shape pool2dShape(std::span<const int64_t> input, const Window2d &window);

Tensor pool2d(PoolKind kind, const Array *input, const Window2d &window, mm::IAllocator &allocator);

/// dL/dx for pooling. Max routes each gradient to the first maximal element of its window.
Tensor pool2dGrad(
    PoolKind kind, const Array *input, const Array *dy, const Window2d &window,
    mm::IAllocator &allocator);

/// y = gamma * (x - mean) / sqrt(var + eps) + beta per channel (axis 1).
Tensor batchNorm(
    const Array *input, const Array *mean, const Array *var, const Array *gamma, const Array *beta,
    double eps, mm::IAllocator &allocator);

/// The three results of training-mode batch normalization, in the order the forward pass writes
/// them: the normalized output and the updated running statistics.
struct BatchNormTrainResult {
    Tensor y;
    Tensor runningMean;
    Tensor runningVar;
};

/// Training-mode batch normalization: the batch statistics are computed per channel over the
/// batch and the trailing (spatial) axes. The normalize uses the BIASED batch variance; the
/// running statistics move toward the batch statistics by `momentum`, the variance toward the
/// UNBIASED batch variance (M/(M-1) correction) — PyTorch's training-mode semantics.
BatchNormTrainResult batchNormTrain(
    const Array *input, const Array *gamma, const Array *beta, const Array *runningMean,
    const Array *runningVar, double momentum, double eps, mm::IAllocator &allocator);

/// The three gradients of training-mode batch normalization: input, gamma and beta.
struct BatchNormTrainGradResult {
    Tensor dx;
    Tensor dgamma;
    Tensor dbeta;
};

/// Gradients of batchNormTrain wrt the input and the affine parameters:
/// dbeta = sum(dy), dgamma = sum(dy*xhat), dx = gamma*inv*(dy - mean(dy) - xhat*mean(dy*xhat))
/// per channel over the batch and spatial axes (xhat the normalized input, inv = 1/sqrt(var+eps)
/// with the biased batch variance).
BatchNormTrainGradResult batchNormTrainGrad(
    const Array *input, const Array *gamma, const Array *dy, double eps, mm::IAllocator &allocator);

} // namespace camel::tensor::kernels
