// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "cost.h"

#include "camel/runtime/core_facts.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace camel::tensor::ops {

namespace {

namespace fact = camel::runtime::fact;
using camel::core::type::Type;

std::optional<fact::TensorShape> shapeOf(const Type *type) {
    return type != nullptr ? fact::shapeOfType(type) : std::nullopt;
}

double extentOf(std::optional<int64_t> extent) {
    return static_cast<double>(extent.value_or(kDefaultExtent));
}

double defaultProduct(size_t factors) {
    double result = 1.0;
    for (size_t i = 0; i < factors; ++i) {
        result *= static_cast<double>(kDefaultExtent);
    }
    return result;
}

/// A scalar (or a value that is no tensor) counts as its one element. An unknown rank is one
/// unknown dimension and is priced by the default extent, not by 1.
double elementCountOf(const Type *type) {
    const std::optional<fact::TensorShape> shape = shapeOf(type);
    if (!shape) {
        return 1.0;
    }
    if (!shape->dims) {
        return static_cast<double>(kDefaultExtent);
    }
    double count = 1.0;
    for (const std::optional<int64_t> extent : *shape->dims) {
        count *= extentOf(extent);
    }
    return count;
}

double operandElements(const camel::ops::CostInputs &inputs, size_t index) {
    return index < inputs.operands.size() ? elementCountOf(inputs.operands[index]) : 1.0;
}

/// The contracted multiply-add count of `lhs @ rhs` (kernels::matmulShape's rank rules). A
/// missing shape or an unknown rank is priced as three unknown dimensions.
double matmulWork(const Type *lhsType, const Type *rhsType) {
    const std::optional<fact::TensorShape> lhs = shapeOf(lhsType);
    const std::optional<fact::TensorShape> rhs = shapeOf(rhsType);
    if (!lhs || !lhs->dims || !rhs || !rhs->dims || lhs->dims->empty() || rhs->dims->empty()) {
        return defaultProduct(3);
    }
    const std::vector<std::optional<int64_t>> &l = *lhs->dims;
    const std::vector<std::optional<int64_t>> &r = *rhs->dims;
    const bool lv                                = l.size() == 1;
    const bool rv                                = r.size() == 1;
    const double k                               = extentOf(l.back());
    const double m                               = lv ? 1.0 : extentOf(l[l.size() - 2]);
    const double n                               = rv ? 1.0 : extentOf(r.back());
    const size_t lb                              = l.size() - (lv ? 1 : 2);
    const size_t rb                              = r.size() - (rv ? 1 : 2);
    const size_t batchRank                       = std::max(lb, rb);
    double batch                                 = 1.0;
    for (size_t i = 0; i < batchRank; ++i) {
        const bool hasL                 = i < lb;
        const bool hasR                 = i < rb;
        const std::optional<int64_t> dl = hasL ? l[lb - 1 - i] : std::nullopt;
        const std::optional<int64_t> dr = hasR ? r[rb - 1 - i] : std::nullopt;
        if (dl && dr) {
            batch *= extentOf(std::max(dl, dr));
        } else if (dl) {
            batch *= extentOf(dl);
        } else if (dr) {
            batch *= extentOf(dr);
        } else {
            batch *= static_cast<double>(kDefaultExtent);
        }
    }
    return batch * k * m * n;
}

/// `conv2d` work from the input, kernel and output shapes: N * Cout * Hout * Wout * Cin * KH * KW.
double convWork(const Type *inputType, const Type *kernelType, const Type *outputType) {
    const std::optional<fact::TensorShape> input  = shapeOf(inputType);
    const std::optional<fact::TensorShape> kernel = shapeOf(kernelType);
    const std::optional<fact::TensorShape> output = shapeOf(outputType);
    if (!input || !input->dims || !kernel || !kernel->dims || !output || !output->dims ||
        input->dims->size() < 4 || kernel->dims->size() < 4 || output->dims->size() < 4) {
        return defaultProduct(7);
    }
    const auto &i   = *input->dims;
    const auto &ker = *kernel->dims;
    const auto &o   = *output->dims;
    return extentOf(i[0]) * extentOf(o[1]) * extentOf(o[2]) * extentOf(o[3]) * extentOf(i[1]) *
           extentOf(ker[2]) * extentOf(ker[3]);
}

} // namespace

double elementwiseCost(const camel::ops::CostInputs &inputs) {
    return elementCountOf(inputs.result);
}

double reductionCost(const camel::ops::CostInputs &inputs) { return operandElements(inputs, 0); }

double broadcastCost(const camel::ops::CostInputs &inputs) { return elementCountOf(inputs.result); }

double layoutCost(const camel::ops::CostInputs &inputs) { return elementCountOf(inputs.result); }

double matmulCost(const camel::ops::CostInputs &inputs) {
    return inputs.operands.size() >= 2 ? matmulWork(inputs.operands[0], inputs.operands[1])
                                       : defaultProduct(3);
}

double matmulGradCost(const camel::ops::CostInputs &inputs) {
    return inputs.operands.size() >= 3 ? matmulWork(inputs.operands[1], inputs.operands[2])
                                       : defaultProduct(3);
}

double linearCost(const camel::ops::CostInputs &inputs) {
    if (inputs.operands.size() < 2) {
        return defaultProduct(3);
    }
    double work = matmulWork(inputs.operands[0], inputs.operands[1]);
    if (inputs.operands.size() >= 3 && inputs.operands[2] != nullptr) {
        work += elementCountOf(inputs.result);
    }
    return work;
}

double conv2dCost(const camel::ops::CostInputs &inputs) {
    if (inputs.operands.size() < 2) {
        return defaultProduct(7);
    }
    double work = convWork(inputs.operands[0], inputs.operands[1], inputs.result);
    if (inputs.operands.size() >= 3 && inputs.operands[2] != nullptr) {
        work += elementCountOf(inputs.result);
    }
    return work;
}

double conv2dGradCost(const camel::ops::CostInputs &inputs) {
    if (inputs.operands.size() < 3) {
        return defaultProduct(7);
    }
    return convWork(inputs.operands[0], inputs.operands[1], inputs.operands[2]);
}

double conv2dBiasGradCost(const camel::ops::CostInputs &inputs) {
    // `conv2d_bias_grad(bias, dy)`: the channels are summed over the cotangent's elements, not
    // over the bias's one value per channel.
    if (inputs.operands.size() >= 2) {
        return elementCountOf(inputs.operands[1]);
    }
    return elementCountOf(inputs.result);
}

double conv2dShapedInputGradCost(const camel::ops::CostInputs &inputs) {
    if (inputs.operands.size() < 2) {
        return defaultProduct(7);
    }
    const std::optional<fact::TensorShape> kernel = shapeOf(inputs.operands[0]);
    const std::optional<fact::TensorShape> dy     = shapeOf(inputs.operands[1]);
    if (!kernel || !kernel->dims || kernel->dims->size() < 4 || !dy || !dy->dims ||
        dy->dims->size() < 4) {
        return defaultProduct(7);
    }
    const auto &k = *kernel->dims;
    double work   = 1.0;
    for (const std::optional<int64_t> extent : *dy->dims) {
        work *= extentOf(extent);
    }
    return work * extentOf(k[1]) * extentOf(k[2]) * extentOf(k[3]);
}

double conv2dShapedKernelGradCost(const camel::ops::CostInputs &inputs) {
    if (inputs.operands.size() < 2) {
        return defaultProduct(7);
    }
    // `conv2d_kernel_grad_shaped(input, dy)`: the result is the kernel's shape, so the same
    // product as the forward convolution answers from input, result and cotangent.
    return convWork(inputs.operands[0], inputs.result, inputs.operands[1]);
}

double conv2dShapedBiasGradCost(const camel::ops::CostInputs &inputs) {
    return inputs.operands.empty() ? elementCountOf(inputs.result)
                                   : elementCountOf(inputs.operands[0]);
}

} // namespace camel::tensor::ops