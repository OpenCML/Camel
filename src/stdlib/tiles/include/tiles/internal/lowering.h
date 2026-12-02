// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The graph operators Tiles can lower and the recipes used to lower them.

#pragma once

#include "camel/core/oper_id.h"
#include "camel/runtime/node_kind.h"
#include "tiles/dtype.h"

#include <optional>
#include <string>
#include <string_view>

namespace camel::core::type {
class Type;
}

namespace camel::runtime {
class GCGraph;
class Program;
namespace fact {
class FactStore;
}
} // namespace camel::runtime

namespace camel::tiles {
enum class LoweringKind {
    StaticQuery,
    ScalarIdentity,
    IntegerToDouble,
    FloatToDouble,
    DoubleToFloat,
    ScalarArithmetic,
    CoreSlice,
    ArrayConversion,
    UnsupportedArrayConversion,
    InversePermutation,
    WholeReduction,
    AxisReduction,
    PositionReduction,
    SumTo,
    CastLike,
    View,
    Take,
    CrossEntropyLabels,
    Fill,
    MatmulGradient,
    Sgd,
    AdamZeroTrees,
    AdamUpdateTrees,
    Unary,
    Binary,
    Comparison,
    Matmul,
    Reshape
};

struct OperatorLowering {
    LoweringKind kind;
    std::string_view opcode;
    DType scalarWidth = DType::F32;
    bool supported() const { return kind != LoweringKind::UnsupportedArrayConversion; }
};

const OperatorLowering *operatorLowering(core::OperId oper);

/// Whether this graph node licenses a library matmul accumulation order.
bool allowsLibraryMatmul(const runtime::GCGraph &graph, uint32_t node);

/// Whether all leaves of a nonempty static parameter can be bound to device inputs.
bool supportsStaticParameter(core::type::Type *type);
bool supportsRuntimeParameter(core::type::Type *type);

/// Adam's device ABI carries f32 trainable leaves and supported discrete leaves.
bool supportsAdamParameter(core::type::Type *type);

/// A solely consumed tensor shape that can specialize a sum_to in the same device region.
std::optional<runtime::gc_node_ref_t>
shapeQueryForSumTo(const runtime::GCGraph &graph, runtime::gc_node_ref_t node);

/// The static lowering result for a candidate whose data operands are deferred inputs.
/// Returns an empty string when the operator can be outlined.
std::string operatorEligibility(
    const runtime::Program &program, const runtime::GCGraph &graph, runtime::gc_node_ref_t node,
    runtime::fact::FactStore &facts, bool invocationShapes = false);
} // namespace camel::tiles
