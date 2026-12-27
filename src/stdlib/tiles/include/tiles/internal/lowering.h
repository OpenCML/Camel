// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The graph operators Tiles can lower and the recipes used to lower them.

#pragma once

#include "camel/core/oper_id.h"
#include "camel/graph/node_kind.h"
#include "tiles/dtype.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace camel::core::type {
class Type;
}
namespace camel::core::context {
class Context;
}

namespace camel::runtime {
class GCGraph;
struct ResourceOwner;
} // namespace camel::runtime
namespace camel::facts {
class Store;
} // namespace camel::facts

namespace camel::tiles {
enum class LoweringKind {
    StaticQuery,
    StaticShapeIndex,
    StaticIntegerEquality,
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
    Softmax,
    SoftmaxGradient,
    LayerNorm,
    Fill,
    MatmulGradient,
    Sgd,
    AdamZeroTrees,
    AdamRatesStep,
    AdamUpdateTrees,
    Unary,
    Binary,
    Comparison,
    Select,
    ShapeFill,
    Matmul,
    Reshape
};

struct OperatorLowering {
    LoweringKind kind;
    std::string_view opcode;
    DType scalarWidth = DType::F32;
    // For recipes without a Tensor signature, the norm operands whose values fix the plan.
    uint64_t staticOperands = 0;
    // Normal operands whose array leaves supply headers only (element type and extents).
    uint64_t typeOnlyOperands = 0;
    uint16_t semanticMajor    = 1;
    // Within this lowering family these ordinary operands determine its complete device check.
    // A shared submission still executes the checks and observes the earliest fault.
    uint64_t faultOperands = 0;
    // The trailing normal arguments carry the checked extents of the corresponding data operands.
    size_t statedExtents = 0;
    bool supported() const { return kind != LoweringKind::UnsupportedArrayConversion; }
};

const OperatorLowering *operatorLowering(core::OperId oper);

inline constexpr std::string_view runtimeShapeDependency = "runtime_shape_dependency";

/// An index or shape operand whose value the graph cannot establish before execution.
std::optional<size_t> runtimeShapeOperand(
    const runtime::GCGraph &graph, runtime::gc_node_ref_t node,
    std::span<const runtime::gc_node_ref_t> metadataInputs = {});

/// Whether this graph node licenses a library matmul accumulation order.
bool allowsLibraryMatmul(const runtime::GCGraph &graph, uint32_t node);

/// Whether all leaves of a nonempty static parameter can be bound to device inputs.
bool supportsStaticParameter(core::type::Type *type);
bool supportsRuntimeParameter(core::type::Type *type);

/// Adam's device ABI carries f32 trainable leaves and supported discrete leaves.
bool supportsAdamParameter(core::type::Type *type);

/// A solely consumed tensor shape that can specialize a declared integer-list operand.
std::optional<runtime::gc_node_ref_t>
shapeQueryForPlanAttribute(const runtime::GCGraph &graph, runtime::gc_node_ref_t node);

/// Whether kernel argument `index` of `oper` fixes the plan of its lowering rather than a value the
/// computation reads: a declared static operand, or an integer, integer-list or boolean parameter.
bool planAttribute(core::OperId oper, size_t index);

/// The second argument when the operator declares it as an integer-list plan attribute.
std::optional<runtime::gc_node_ref_t>
integerListPlanInput(const runtime::GCGraph &graph, runtime::gc_node_ref_t node);

/// A declared shape query or embedded i64 array indexed by a static integer. When requested,
/// also prove the position is in range before moving the read into a region.
std::optional<runtime::gc_node_ref_t> staticIndexSource(
    const runtime::GCGraph &graph, runtime::gc_node_ref_t node, bool requireInRange = false);

/// A last/length/empty reader of a loop whose delivered sequence is read only by terminal readers.
bool terminalReaderOfTerminalLoop(
    const runtime::ResourceOwner &graphs, const runtime::GCGraph &graph,
    runtime::gc_node_ref_t node, camel::facts::Store &facts);

/// The static lowering result for a candidate whose data operands are deferred inputs.
/// Returns an empty string when the operator can be outlined.
std::string operatorEligibility(
    const runtime::ResourceOwner &graphs,
    const std::shared_ptr<camel::core::context::Context> &context, const runtime::GCGraph &graph,
    runtime::gc_node_ref_t node, camel::facts::Store &facts, bool invocationShapes = false,
    std::span<const runtime::gc_node_ref_t> metadataInputs = {});
} // namespace camel::tiles
