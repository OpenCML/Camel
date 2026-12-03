// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "../tensor.h"
#include <algorithm>
#include <span>
#include <string>
#include <vector>

namespace camel::tensor::kernels {

inline constexpr double kLayerNormEpsilon = 1e-5;

inline void checkLayerNormShape(
    std::span<const int64_t> x, std::span<const int64_t> gamma, std::span<const int64_t> beta) {
    const size_t normRank = gamma.size();
    if (normRank == 0 || normRank > x.size() || !std::ranges::equal(gamma, beta))
        throw ShapeError("layer_norm: gamma and beta must share the normalized trailing shape");
    const size_t offset = x.size() - normRank;
    if (!std::ranges::equal(gamma, x.subspan(offset)))
        throw ShapeError("layer_norm: gamma shape does not match the input's trailing dimensions");

    // The rank-two declaration selects the last axis. For higher ranks the trailing block
    // must have a unique start, since a shape alone cannot identify another valid axis.
    if (x.size() < 3 || !offset)
        return;
    std::vector<size_t> starts;
    for (size_t start = 0; start <= offset; ++start)
        if (std::ranges::equal(gamma, x.subspan(start, normRank)))
            starts.push_back(start);
    if (starts.size() <= 1)
        return;

    std::string fits;
    for (size_t k = 0; k < starts.size(); ++k) {
        if (k != 0)
            fits += (k + 1 == starts.size()) ? " or " : ", ";
        fits += "from " + std::to_string(starts[k]);
    }
    std::string shape;
    for (size_t d = 0; d < x.size(); ++d)
        shape += (d == 0 ? "" : ", ") + std::to_string(x[d]);
    throw ShapeError(
        "layer_norm: the [" + std::to_string(gamma.front()) +
        "] parameter fits the trailing axes " + fits + " of the tensor's shape [" + shape +
        "] and does not say which one; a parameter that fits more than one trailing start "
        "is refused");
}

} // namespace camel::tensor::kernels
