// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The price formulas of the tensor operators.
 *
 * An operator's price is one item of its record (camel/ops/operator_record.h): a constant or a
 * formula over the types of the call's ordinary operands and its result. These functions are the
 * formulas the tensor definitions state beside their inference and kernels; OpRegistry::add
 * writes each into the operator's record through the same C++ entrance the core's scalar prices
 * use. The shapes are read through core.shape (camel/runtime/core_facts.h), the one numeric shape
 * fact the graph module's shape_dims also answers from.
 *
 * A dimension nobody stated is priced with the target library's default extent below, never as 1.
 * The CPU table is not calibrated yet (cost-model 3.5): the constant prices and these formulas
 * all use coefficient 1, and the default extent is this library's stated parameter until the
 * measured table replaces it.
 */

#pragma once

#include "camel/ops/operator_record.h"

namespace camel::tensor::ops {

/// The extent a dimension nobody stated is priced with. Uncalibrated CPU target parameter.
inline constexpr int64_t kDefaultExtent = 64;

/// A price is one run's work relative to the cheapest run: the result's element count.
double elementwiseCost(const camel::ops::CostInputs &inputs);

/// A reduction reads every input element once.
double reductionCost(const camel::ops::CostInputs &inputs);

/// A broadcast and a layout copy (transpose, permute, reshape, concat) write the result's elements.
double broadcastCost(const camel::ops::CostInputs &inputs);
double layoutCost(const camel::ops::CostInputs &inputs);

/// A matrix product is one multiply-add per (batch, m, n, k) combination. Its gradient operators
/// take the same work from the two factors they read after the cotangent.
double matmulCost(const camel::ops::CostInputs &inputs);
double matmulGradCost(const camel::ops::CostInputs &inputs);

/// `x @ w + b`: the matrix product plus one elementwise add per result element when a bias is
/// given.
double linearCost(const camel::ops::CostInputs &inputs);

/// `conv2d`: one multiply-add per (N, Cout, Hout, Wout, Cin, KH, KW) combination.
double conv2dCost(const camel::ops::CostInputs &inputs);

/// The convolution gradients take their work from the upstream cotangent's output shape.
double conv2dGradCost(const camel::ops::CostInputs &inputs);
double conv2dBiasGradCost(const camel::ops::CostInputs &inputs);

/// The shaped convolution gradients read fewer shapes than the forward pair: the input gradient
/// derives the forward input's extents from the kernel and the cotangent, the kernel gradient
/// reads the kernel shape from its own result, and the bias gradient sums the cotangent.
double conv2dShapedInputGradCost(const camel::ops::CostInputs &inputs);
double conv2dShapedKernelGradCost(const camel::ops::CostInputs &inputs);
double conv2dShapedBiasGradCost(const camel::ops::CostInputs &inputs);

} // namespace camel::tensor::ops