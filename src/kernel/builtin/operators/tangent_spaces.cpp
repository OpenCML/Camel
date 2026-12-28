// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Tangent spaces of the builtin scalar and array types, and the one marker the transform library
 * reads from the derivative registry without loading the C++ autodiff engine.
 */

#include "tangent_spaces.h"

#include "camel/core/derivative.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/type/base.h"

#include <string>

using namespace camel::core;
using namespace camel::core::rtdata;
using camel::core::type::Type;
using camel::core::type::TypeCode;

namespace {

struct F64 {
    static slot_t value(double v) { return toSlot<Float64>(v); }
    static constexpr std::string_view add = "std:op/add_d";
};

struct F32 {
    static slot_t value(double v) { return toSlot<Float32>(static_cast<Float32>(v)); }
    static constexpr std::string_view add = "std:op/add_f";
};

// A float's tangent space is the type itself; the zero of a narrow width goes through the half
// conversion, which `toSlot` has no overload for.
struct BF16 {
    static slot_t value(double v) { return halfFromFloat<BFloat16>(static_cast<float>(v)); }
    static constexpr std::string_view add = "std:op/add_bf";
};

struct F16 {
    static slot_t value(double v) { return halfFromFloat<Float16>(static_cast<float>(v)); }
    static constexpr std::string_view add = "std:op/add_f6";
};

template <typename F> TangentSpace floatTangentSpace() {
    TangentSpace space;
    space.addUri = std::string(F::add);
    space.zero   = F::value(0.0);
    return space;
}

} // namespace

void registerBuiltinTangentSpaces() {
    auto &registry = DerivativeRegistry::instance();
    registry.setTangentSpace(TypeCode::Float64, floatTangentSpace<F64>());
    registry.setTangentSpace(TypeCode::Float32, floatTangentSpace<F32>());
    registry.setTangentSpace(TypeCode::BFloat16, floatTangentSpace<BF16>());
    registry.setTangentSpace(TypeCode::Float16, floatTangentSpace<F16>());
    // Arrays have no entry of their own either: their tangent is the array of their elements'
    // tangents, and adding two of them is elementwise (design principles 12.1).
    TangentSpace arraySpace;
    arraySpace.addUri       = "std:tangent/add_arr";
    arraySpace.zerosLikeUri = "std:tangent/zeros_arr";
    // One position's gradient goes back to its place by slot: the core's arrays hold their
    // elements one slot each, and a position on a deeper dimension takes the slab along it, which
    // the same scatter places (`:tangent/scatter_add_arr(base, i, delta[, axis])`, save that the
    // reverse loop scatters the element a round took, the first dimension's, so it writes no
    // axis).
    arraySpace.scatterUri = "std:tangent/scatter_add_arr";
    registry.setTangentSpace(TypeCode::Array, std::move(arraySpace));
    // `:tangent/zeros_arr` has no gradient to pass on: its values are the zero tangents of the
    // elements of its input, so the only thing it takes from that input is its length. The
    // transform library checks for this marker without loading the C++ engine.
    registry.setRule("std:tangent/zeros_arr", noGradient);
}