// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Checked tensor schedules and interval-based storage reuse for one ordered stream.

#include "camel/core/operator_table.h"
#include "camel/core/rtdata/half.h"
#include "src/stdlib/tensor/kernels/normalization.h"
#include "tiles/device.h"
#include "tiles/dtype.h"
#include "tiles/internal/access.h"
#include "tiles/internal/kernel_ir.h"
#include "tiles/internal/row_kernel.h"
#include "tiles/program.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace camel::tiles {
const void *hostData(const Node &node) {
    if (node.scalarBits)
        return &*node.scalarBits;
    if (!node.integerData.empty())
        return node.integerData.data();
    if (!node.boolData.empty())
        return node.boolData.data();
    return node.data.empty() ? nullptr : node.data.data();
}
std::vector<std::byte> hostStorage(const Node &node) {
    const size_t width = dtypeWidth(node.dtype);
    std::vector<std::byte> storage(bytes(node));
    if (node.dtype == DType::Bool) {
        if (!node.data.empty() || node.scalarBits || !node.integerData.empty() ||
            node.boolData.size() != storage.size())
            throw std::runtime_error("invalid bool host copy");
        if (!storage.empty())
            std::memcpy(storage.data(), node.boolData.data(), storage.size());
        return storage;
    }
    if (!node.boolData.empty())
        throw std::runtime_error("bool host copy requires bool storage");
    if (node.dtype == DType::I64) {
        if (!node.data.empty() || node.scalarBits ||
            node.integerData.size() != storage.size() / sizeof(int64_t))
            throw std::runtime_error("invalid i64 host copy");
        if (!storage.empty())
            std::memcpy(storage.data(), node.integerData.data(), storage.size());
        return storage;
    }
    if (!node.integerData.empty())
        throw std::runtime_error("integer host copy requires i64 storage");
    if (storage.empty())
        return storage;
    // A scalar leaf's value is its own bits, not an f32 array: `hostData` answers the same and the
    // upload copies from here. An f64 leaf therefore contributes the eight bytes it was given, and
    // not the low half of an f32 or the zeros an empty `data` would leave (a scalar keeps its value
    // in `scalarBits`, so the array is legitimately empty).
    if (node.scalarBits) {
        if (width != sizeof(uint64_t) || storage.size() != sizeof(uint64_t))
            throw std::runtime_error("a scalar host copy is eight bytes");
        std::memcpy(storage.data(), &*node.scalarBits, width);
        return storage;
    }
    if (width == sizeof(float)) {
        std::memcpy(storage.data(), node.data.data(), storage.size());
        return storage;
    }
    if (width == sizeof(double)) {
        // An f64 value the host copy holds as numbers: widening f32 to f64 is exact, so this is the
        // value and not a rounding.
        for (size_t i = 0; i < node.data.size(); ++i) {
            const double value = static_cast<double>(node.data[i]);
            std::memcpy(storage.data() + i * width, &value, width);
        }
        return storage;
    }
    if (width != 2)
        throw std::runtime_error(
            "no host storage rule for a " + std::to_string(width) + "-byte element");
    // A narrow element holds the value the host copy widened, rounded once into the element type.
    // This is the single place a bf16 or f16 node becomes bytes, so there is one rounding and the
    // buffer the device reads is the buffer this rounding produced.
    for (size_t i = 0; i < node.data.size(); ++i) {
        const float value = node.data[i];
        const uint16_t bits =
            node.dtype == DType::BF16 ? core::rtdata::bfloat16FromFloat(value)
                                  : core::rtdata::float16FromFloat(value);
        std::memcpy(storage.data() + i * width, &bits, width);
    }
    return storage;
}
size_t bytes(const Node &node) {
    if (!node.results.empty())
        return 0; // Operation producers carry dependencies; only their results hold values.
    // The width is the element's own: a fixed "eight bytes for f64, four otherwise" would make an
    // i64 value four bytes per element and read half of it, and an "else" would make a bf16 value
    // four bytes and read past it. dtypeWidth is exhaustive over the
    // element types, so a type added to the enum cannot fall through to a size that is not its own.
    const size_t width = dtypeWidth(node.dtype);
    const size_t count = elements(node.shape);
    if (count > SIZE_MAX / width)
        throw std::runtime_error("typed tensor byte size overflows");
    return count * width;
}
size_t elements(const Shape &shape) {
    size_t count = 1;
    for (int64_t d : shape) {
        if (d < 0 || static_cast<uint64_t>(d) >
                         std::numeric_limits<size_t>::max() / std::max(count, size_t(1)))
            throw std::runtime_error("invalid or overflowing tensor shape");
        count *= static_cast<size_t>(d);
    }
    if (count > std::numeric_limits<size_t>::max() / sizeof(float))
        throw std::runtime_error("tensor byte size overflows");
    return count;
}

namespace {
bool unary(const std::string &op) {
    return std::string("|neg|abs|exp|log|sqrt|rsqrt|relu|gelu|").find("|" + op + "|") !=
           std::string::npos;
}
bool binary(const std::string &op) {
    return std::string("|add|subtract|multiply|divide|maximum|minimum|gelu_grad|")
               .find("|" + op + "|") != std::string::npos;
}
bool indexedScalar(const std::string &op) {
    return unary(op) || binary(op) || kernel::tensorComparison(op) || op == "where" ||
           op == "reshape" || op == "reindex" || op == "cast_f32" || op == "cast_f64";
}
bool scalar64(const std::string &op) {
    return op == "constant64" || op == "scalar_add" || op == "scalar_sub" || op == "scalar_mul" ||
           op == "scalar_div" || op == "scalar_neg" || op == "scalar_sqrt";
}
bool orderedAxis(const std::string &op) { return op == "sum_axis" || op == "mean_axis"; }
bool exportedPointwisePair(const Program &p, size_t first, size_t second) {
    const auto &a = p.nodes.at(first), &b = p.nodes.at(second);
    return a.dtype == DType::F32 && b.dtype == DType::F32 && a.shape == b.shape &&
           elementwise(a.op) && elementwise(b.op) && kernel::canonicalPointwise(p, a) &&
           kernel::canonicalPointwise(p, b) && std::ranges::count(b.inputs, first) == 1 &&
           std::ranges::find(p.outputs, first) != p.outputs.end();
}
bool orderedEpilogue(const Program &p, size_t reduction, const Node &member) {
    const auto &reducer = p.nodes[reduction];
    if (member.shape != reducer.shape)
        return false;
    // Whole means already run in one thread. Keep their producers parallel and only attach
    // the scalar widening, after the reduction has rounded to its declared result type.
    if (reducer.op == "mean_all")
        return member.op == "cast_f64" && member.inputs.size() == 1 &&
               member.inputs.front() == reduction;
    return elementwise(member.op) && kernel::canonicalPointwise(p, member);
}
bool parallelMaximum(const Program &p, const Node &n) {
    if (!n.indexing || n.semantic >= p.contracts.size() || !elements(n.shape))
        return false;
    const auto &shape = p.nodes[n.inputs[0]].shape;
    // The block kernel reads through reductionAccess(row, ordinal). Its only
    // shape-derived traversal bound must equal the core contribution count;
    // repeated or otherwise mapped contributions remain valid parallel inputs.
    if (shape.empty() || n.attributes.size() != 1 || n.attributes[0] < 0 ||
        size_t(n.attributes[0]) + 1 != shape.size() ||
        kernel::reductionAccess(p, n, kernel::IndexExpr(0), kernel::IndexExpr(0)).count !=
            size_t(shape.back()))
        return false;
    const auto *declaration = p.contracts[n.semantic].declaration;
    if (!declaration || n.indexing->law >= declaration->laws.size())
        return false;
    const auto &law    = declaration->laws[n.indexing->law];
    const auto freedom = core::sem::reorderFreedom(law, n.permissions);
    return law.kind == core::sem::LawKind::Max && law.input == core::type::TypeCode::Float32 &&
           law.accumulator == core::type::TypeCode::Float32 &&
           law.result == core::type::TypeCode::Float32 &&
           law.finalize == core::sem::LawFinalize::None && law.initBits == 0xff800000U &&
           freedom.regroup && freedom.permute && freedom.blockIdentity;
}
[[noreturn]] void invalidPlan(std::string_view message) {
    throw std::runtime_error(std::string("invalid tiles plan: ").append(message));
}
void require(bool valid, std::string_view message) {
    if (!valid)
        invalidPlan(message);
}
Shape broadcast(const Shape &a, const Shape &b) {
    Shape result(std::max(a.size(), b.size()), 1);
    for (size_t i = 0; i < result.size(); ++i) {
        int64_t x = i < a.size() ? a[a.size() - 1 - i] : 1;
        int64_t y = i < b.size() ? b[b.size() - 1 - i] : 1;
        require(x == y || x == 1 || y == 1, "incompatible broadcast extents");
        result[result.size() - 1 - i] = x == 1 ? y : x;
    }
    return result;
}
struct Lifetime {
    size_t begin = 0, end = 0;
    bool materialized = false;
    size_t adamDonor  = SIZE_MAX;
};
std::vector<Lifetime> lifetimes(const Program &p) {
    std::vector<Lifetime> life(p.nodes.size());
    for (size_t stage = 0; stage < p.launches.size(); ++stage) {
        const auto &launch = p.launches[stage];
        for (auto output : launch.outputs)
            life[output] = {stage + 1, stage + 1, true};
        for (auto id : launch.members)
            for (auto in : p.nodes[id].inputs)
                if (std::find(launch.members.begin(), launch.members.end(), in) ==
                    launch.members.end()) {
                    if (p.nodes[in].op == "input")
                        life[in].materialized = true;
                    life[in].end = std::max(life[in].end, stage + 1);
                }
    }
    for (auto output : p.outputs) {
        if (p.nodes[output].op == "input")
            life[output].materialized = true;
        life[output].end = p.launches.size() + 1;
    }
    for (size_t stage = 0; stage < p.launches.size(); ++stage) {
        const auto &launch = p.launches[stage];
        if (launch.implementation != "adam_leaf" || !launch.elements)
            continue;
        // adamLeafBody binds param, grad and both moments at the current element index
        // before any store. Only its own three same-index outputs have this contract.
        const auto &inputs          = p.nodes.at(launch.node).inputs;
        constexpr size_t operands[] = {0, 2, 3};
        for (size_t i = 0; i < 3; ++i) {
            const size_t donor = inputs.at(operands[i]), out = launch.outputs.at(i);
            const auto &source = p.nodes.at(donor), &target = p.nodes.at(out);
            if (source.op != "input" && !source.resident && life[donor].materialized &&
                life[donor].end == stage + 1 && source.dtype == target.dtype &&
                source.shape == target.shape && std::ranges::count(inputs, donor) == 1)
                life[out].adamDonor = donor;
        }
    }
    return life;
}
} // namespace

bool elementwise(const std::string &op) { return unary(op) || binary(op); }

// The two reductions whose result is a position rather than an accumulated value.
bool positional(const std::string &op) { return op == "argmax_axis" || op == "argmin_axis"; }

kernel::TakeGeometry kernel::takeGeometry(const Program &p, const Node &n) {
    namespace sem = core::sem;
    require(
        n.op == "take" && n.inputs.size() == 2 && n.indexing && n.semantic < p.contracts.size() &&
            n.attributes.empty() && n.offset == 0 && n.strides.empty(),
        "take requires its core gather contract");
    const auto &input   = p.nodes.at(n.inputs[0]);
    const auto &indices = p.nodes.at(n.inputs[1]);
    require(
        (n.dtype == DType::F32 || n.dtype == DType::I64) && input.dtype == n.dtype &&
            indices.dtype == DType::I64 && indices.shape.size() == 1 && !input.shape.empty(),
        "take requires f32 or i64 data and rank-1 i64 indices");
    auto output    = input.shape;
    output.front() = indices.shape.front();
    require(n.shape == output, "take output shape");

    const auto &instance = *n.indexing;
    const auto *decl     = p.contracts[n.semantic].declaration;
    require(
        decl && decl->faults &&
            *decl->faults == std::vector<sem::FaultSpec>{{sem::FaultKind::IndexOutOfRange, 1}} &&
            instance.extents() == std::optional<Shape>(output) && instance.domain.guard.empty() &&
            instance.domain.constraints.empty() && instance.checks.empty() &&
            instance.norm.size() == 2 && instance.with.empty() && instance.law == sem::kNoLaw,
        "unsupported take iteration or entry-fault contract");
    const auto &read  = instance.norm[0];
    const auto &index = instance.norm[1];
    const auto &write = instance.output;
    require(
        read.kind == sem::AccessKind::Indirect && read.onInvalid == sem::OnInvalid::Fault &&
            read.valid.empty() && read.indirect && read.indirect->axis == 0 &&
            read.indirect->indexOperand == 1 && read.coords.size() == output.size() &&
            read.coords[0] == sem::kNoExpr && index.kind == sem::AccessKind::Affine &&
            index.valid.empty() && !index.indirect &&
            index.onInvalid == sem::OnInvalid::Unreachable && index.coords.size() == 1 &&
            read.indirect->indexCoords == index.coords && write.mode == sem::WriteMode::Unique &&
            !write.indirect && write.valid.empty() && write.coords.size() == output.size(),
        "unsupported take gather access");
    const auto isDim = [&](sem::ExprId coordinate, size_t axis) {
        if (coordinate >= instance.exprs.size())
            return false;
        const auto &expr = instance.exprs[coordinate];
        return expr.op == sem::ExprOp::Dim && expr.value == static_cast<int64_t>(axis);
    };
    require(isDim(index.coords[0], 0), "unsupported take index map");
    for (size_t axis = 0; axis < output.size(); ++axis)
        require(
            instance.domain.dims[axis].role == sem::DimRole::Parallel &&
                isDim(write.coords[axis], axis) && (!axis || isDim(read.coords[axis], axis)),
            "unsupported take row map");
    const auto extent = std::ranges::find_if(instance.domain.params, [](const sem::Param &param) {
        return param.source == sem::ParamSource::Extent && param.operand == 0 && param.axis == 0;
    });
    require(
        extent != instance.domain.params.end() && extent->value == input.shape.front(),
        "take source bounds disagree with its core contract");
    return {
        .rows      = static_cast<size_t>(indices.shape.front()),
        .inputRows = static_cast<size_t>(*extent->value),
        .rowWidth  = elements(Shape(output.begin() + 1, output.end()))};
}

kernel::SoftmaxGradientGeometry kernel::softmaxGradientGeometry(const Program &p, const Node &n) {
    require(
        n.op == "softmax_grad" && n.semantic < p.contracts.size() &&
            p.contracts[n.semantic].uri == "tensor:softmax_grad" && !n.indexing &&
            n.dtype == DType::F32 && n.inputs.size() == 2 && n.attributes.size() == 1 &&
            n.offset == 0 && n.strides.empty(),
        "softmax gradient requires its f32 operator contract");
    const auto axis = n.attributes.front();
    require(axis >= 0 && static_cast<size_t>(axis) < n.shape.size(), "softmax gradient axis");
    for (const auto input : n.inputs)
        require(
            p.nodes[input].dtype == n.dtype && p.nodes[input].shape == n.shape,
            "softmax gradient operand shape or type");
    const auto count = elements(n.shape);
    if (!count)
        return {};
    const size_t extent = n.shape[axis];
    size_t stride       = 1;
    for (size_t dim = static_cast<size_t>(axis) + 1; dim < n.shape.size(); ++dim)
        stride *= n.shape[dim];
    return {count / extent, extent, stride};
}

std::optional<kernel::LayerNormStage> kernel::layerNormStage(std::string_view op) {
    using enum LayerNormStage;
    if (op == "layer_norm")
        return Forward;
    if (op == "layer_norm_grad_input")
        return GradInput;
    if (op == "layer_norm_stats")
        return Stats;
    if (op == "layer_norm_grad_gamma")
        return GradGamma;
    if (op == "layer_norm_grad_beta")
        return GradBeta;
    return std::nullopt;
}

kernel::LayerNormGeometry kernel::layerNormGeometry(const Program &p, const Node &n) {
    using enum LayerNormStage;
    const auto stage = layerNormStage(n.op);
    require(
        stage && n.semantic < p.contracts.size() && !n.indexing && !n.offset && n.strides.empty(),
        "layer_norm requires its operator contract");
    require(
        p.contracts[n.semantic].uri ==
            (*stage == Forward ? "tensor:layer_norm" : "tensor:layer_norm_grad"),
        "unexpected layer_norm operator contract");

    const auto operand = [&](size_t i, DType dtype) -> const Node & {
        const auto &input = p.nodes.at(n.inputs.at(i));
        require(input.dtype == dtype, "layer_norm operand type");
        return input;
    };
    const auto epsilon = [&](size_t i) {
        require(operand(i, DType::F64).shape.empty(), "layer_norm epsilon must be a scalar");
    };
    const auto rowsOf = [&](const Shape &x, size_t width) {
        const auto count = elements(x);
        require(!count || (width && count % width == 0), "layer_norm requires complete rows");
        require(*stage == Forward || width <= count, "layer_norm gradient row is wider than input");
        return width ? count / width : size_t{0};
    };

    if (*stage == Stats) {
        require(
            n.dtype == DType::F64 && n.inputs.size() == 2 && n.attributes.size() == 1 &&
                n.attributes.front() >= 0 && n.shape.size() == 2 && n.shape[1] == 2,
            "layer_norm row statistics layout");
        const size_t width = n.attributes.front();
        const auto rows    = rowsOf(operand(0, DType::F32).shape, width);
        epsilon(1);
        require(rows == static_cast<size_t>(n.shape.front()), "layer_norm statistics row count");
        return {rows, width};
    }

    require(n.dtype == DType::F32 && n.attributes.empty(), "layer_norm result layout");
    if (*stage == GradBeta) {
        require(n.inputs.size() == 1, "layer_norm beta gradient arity");
        const auto width = elements(n.shape);
        return {rowsOf(operand(0, DType::F32).shape, width), width};
    }
    const auto &x = operand(0, DType::F32).shape;
    if (*stage == GradGamma) {
        require(
            n.inputs.size() == 3 && operand(1, DType::F32).shape == x,
            "layer_norm gamma gradient operand shape");
        const auto width  = elements(n.shape);
        const auto rows   = rowsOf(x, width);
        const auto &stats = operand(2, DType::F64);
        require(
            stats.op == "layer_norm_stats" && stats.inputs.front() == n.inputs.front() &&
                stats.shape == Shape{static_cast<int64_t>(rows), 2} &&
                static_cast<size_t>(stats.attributes.front()) == width,
            "layer_norm gamma gradient statistics do not match the input");
        return {rows, width};
    }

    require(n.inputs.size() == 4 && x == n.shape, "layer_norm input result shape");
    const auto &gamma = operand(1, DType::F32).shape;
    const auto &third = operand(2, DType::F32).shape;
    if (*stage == Forward)
        tensor::kernels::checkLayerNormShape(x, gamma, third);
    else
        require(x == third, "layer_norm input gradient operand shape");
    epsilon(3);
    const auto width = elements(gamma);
    return {rowsOf(x, width), width};
}

kernel::CrossEntropyLabelsGeometry
kernel::crossEntropyLabelsGeometry(const Program &p, const Node &n) {
    namespace sem = core::sem;
    require(
        isCrossEntropyLabelsStage(n.op) && n.semantic < p.contracts.size() && !n.indexing &&
            n.attributes.empty() && n.offset == 0 && n.strides.empty(),
        "class-label loss requires its operator contract");
    const bool grad      = n.op == "ce_labels_grad";
    const auto &contract = p.contracts[n.semantic];
    const auto expected =
        grad ? "nn:softmax_cross_entropy_labels_grad" : "nn:softmax_cross_entropy_labels";
    const auto *decl = contract.declaration;
    require(
        contract.uri == expected && decl &&
            decl->numeric.compute == core::type::TypeCode::Float64 && decl->faults &&
            *decl->faults ==
                std::vector<sem::FaultSpec>{
                    {sem::FaultKind::ShapeMismatch, 0},
                    {sem::FaultKind::ShapeMismatch, 1},
                    {sem::FaultKind::IndexOutOfRange, 1}},
        "unsupported class-label loss declaration");
    if (n.op == "ce_labels_mean") {
        require(
            n.inputs.size() == 1 && n.shape.empty() && n.dtype == DType::F64,
            "class-label mean must produce an f64 scalar");
        const auto &rows = p.nodes.at(n.inputs[0]);
        require(
            rows.op == "ce_labels_rows" && rows.semantic == n.semantic,
            "class-label mean must read its f64 row losses");
        return crossEntropyLabelsGeometry(p, rows);
    }
    require(n.inputs.size() == (grad ? 3u : 2u), "class-label loss operand count");
    const auto &logits = p.nodes.at(n.inputs[0]);
    const auto &labels = p.nodes.at(n.inputs[1]);
    require(
        logits.dtype == DType::F32 && logits.shape.size() == 2 && labels.dtype == DType::I64 &&
            labels.shape.size() == 1,
        "class-label loss input type or rank");
    if (grad) {
        const auto &dy = p.nodes.at(n.inputs[2]);
        require(
            dy.dtype == DType::F64 && dy.shape.empty() && n.dtype == DType::F32 &&
                n.shape == logits.shape,
            "class-label gradient scale or result shape");
    } else {
        require(
            n.dtype == DType::F64 && n.shape == Shape{logits.shape[0]},
            "class-label row loss shape");
    }
    return {
        .rows    = static_cast<size_t>(logits.shape[0]),
        .classes = static_cast<size_t>(logits.shape[1]),
        .labels  = static_cast<size_t>(labels.shape[0])};
}

namespace {
unsigned gridStrideBlocks(const Program &p, const Launch &launch) {
    const auto items  = kernel::launchWorkItems(p, launch);
    const auto blocks = items / launch.blockX + (items % launch.blockX != 0);
    return static_cast<unsigned>(std::clamp(blocks, size_t{1}, size_t{65535}));
}
} // namespace

static void
validateProgram(const Program &p, InputBindings bindings, std::vector<bool> *extentOnly) {
    require(!p.nodes.empty() && !p.outputs.empty(), "missing output");
    auto &table                 = core::OperatorTable::instance();
    const auto declarationEpoch = table.declarationEpoch();
    for (const auto &contract : p.contracts) {
        const auto id = table.lookup(contract.uri);
        require(id.has_value(), "operator contract is no longer registered");
        require(
            table.semantics(*id) == contract.declaration,
            "operator declaration changed; recompile the graph");
        if (contract.key)
            require(
                contract.key->uri() == contract.uri && table.bind(*contract.key) == id,
                "operator semantics changed; recompile the graph");
        else
            require(
                table.semantics(*id) == nullptr,
                "operator gained a semantic declaration; recompile the graph");
    }
    require(
        table.declarationEpoch() == declarationEpoch,
        "operator declarations changed during validation; recompile the graph");
    // A header-only argument still validates its concrete type and extents. An actual
    // reader (or a returned input) must have a complete payload in a bound program.
    std::vector<bool> read(p.nodes.size());
    for (const auto &node : p.nodes)
        for (auto input : node.inputs)
            if (input < read.size())
                read[input] = true;
    size_t outputBytes = 0;
    for (auto output : p.outputs) {
        require(output < p.nodes.size(), "missing output");
        read[output] = true;
        require(p.nodes[output].results.empty(), "operation producer used as output value");
        require(p.nodes[output].op != "literal_f32", "comparison literal used as output value");
        const size_t count = bytes(p.nodes[output]);
        require(count <= SIZE_MAX - outputBytes, "combined output size overflow");
        outputBytes += count;
    }
    for (size_t id = 0; id < p.nodes.size(); ++id) {
        const auto &n = p.nodes[id];
        require(n.op == "loop" || !n.loop, "nonloop node owns a recurrence");
        require(
            n.semantic == SIZE_MAX || n.semantic < p.contracts.size(),
            "missing operator contract");
        if (n.indexing) {
            require(
                n.semantic < p.contracts.size() && p.contracts[n.semantic].declaration,
                "index instance has no operator declaration");
            const auto problem =
                core::sem::validate(*n.indexing, p.contracts[n.semantic].declaration);
            if (problem)
                invalidPlan("invalid core index instance: " + *problem);
        }
        const size_t count = elements(n.shape);
        const bool hasHostPayload = hostData(n) != nullptr;
        bytes(n);
        for (auto in : n.inputs) {
            require(in < id, "dependency is not topologically earlier");
            require(
                p.nodes[in].op != "literal_f32" || kernel::tensorComparison(n.op).has_value() ||
                    n.op == "where",
                "comparison literal used outside its scalar domain");
        }
        require(
            n.op == "loop" || n.op == "adam_leaf" || n.op == "adam_rates_step" || n.results.empty(),
            "nonproducer owns result descriptors");
        if (n.op == "result") {
            require(
                n.inputs.size() == 1 && n.attributes.size() == 1 && n.attributes[0] >= 0,
                "result projection arity or index");
            const auto &producer = p.nodes[n.inputs[0]];
            require(size_t(n.attributes[0]) < producer.results.size(), "result projection index");
            const auto &type = producer.results[size_t(n.attributes[0])];
            require(n.shape == type.shape && n.dtype == type.dtype, "result projection type");
            require(
                !n.resident && !hasHostPayload && !n.indexing && n.offset == 0 && n.strides.empty(),
                "result projection has payload");
            continue;
        }
        for (auto in : n.inputs)
            require(p.nodes[in].results.empty(), "operation producer used as operand value");
        if (n.op == "input") {
            require(
                n.dtype == DType::F32 || n.dtype == DType::I64 || n.dtype == DType::Bool ||
                    (n.dtype == DType::F64 && n.shape.empty()),
                "input payload dtype");
            require(n.inputs.empty(), "input has dependencies");
            require(
                n.dtype == DType::I64 || n.integerData.empty(),
                "integer input needs i64 dtype");
            require(n.dtype == DType::Bool || n.boolData.empty(), "bool input needs bool dtype");
            if ((bindings == InputBindings::Deferred || !read[id]) && !n.resident &&
                !hasHostPayload)
                continue;
            if (n.resident)
                require(
                    !hasHostPayload && n.resident->shape == n.shape &&
                        n.resident->dtype == n.dtype && n.resident->owner &&
                        (n.resident->address || count == 0),
                    "invalid resident input");
            else if (n.dtype == DType::I64)
                require(
                    !n.scalarBits && n.data.empty() && n.integerData.size() == count,
                    "invalid i64 input payload");
            else if (n.dtype == DType::Bool)
                require(
                    !n.scalarBits && n.data.empty() && n.boolData.size() == count &&
                        std::ranges::all_of(n.boolData, [](uint8_t value) { return value <= 1; }),
                    "invalid bool input payload");
            else if (n.dtype == DType::F64)
                require(n.scalarBits.has_value() && n.data.empty(), "invalid scalar input payload");
            else
                require(!n.scalarBits && n.data.size() == count, "invalid input payload");
            continue;
        }
        require(!n.resident, "computed value borrows input storage");
        require(!hasHostPayload, "computed value has host payload");
        // Comparison-only literals are present in the plan for typing and cache
        // identity. The comparison reads their bits directly in scalar IR.
        if (n.op == "literal_f32") {
            require(
                n.dtype == DType::F32 && n.shape.empty() && n.inputs.empty() &&
                    n.attributes.size() == 1 && n.attributes[0] >= 0 &&
                    static_cast<uint64_t>(n.attributes[0]) <= UINT32_MAX && !n.indexing &&
                    n.offset == 0 && n.strides.empty(),
                "f32 comparison literal layout");
            continue;
        }
        if (n.op == "loop") {
            kernel::validateLoopRegion(p, n);
            continue;
        }
        if (n.op == "adam_rates_step") {
            require(
                n.dtype == DType::I64 && n.shape.empty() && n.inputs.size() == 6 &&
                    n.results.size() == 3 && !n.indexing &&
                    (n.attributes.empty() || (n.attributes.size() == 1 && n.attributes[0] == 1)) &&
                    n.offset == 0 && n.strides.empty(),
                "invalid Adam rate step");
            for (size_t i = 0; i != n.inputs.size(); ++i) {
                const auto &input = p.nodes[n.inputs[i]];
                require(
                    input.shape == (i == 0 ? Shape{1} : Shape{}) &&
                        input.dtype == (i == 0 || i == 5 ? DType::I64 : DType::F64),
                    "Adam rate step input type");
            }
            for (size_t i = 0; i != n.results.size(); ++i)
                require(
                    n.results[i].shape == (i == 2 ? Shape{1} : Shape{}) &&
                        n.results[i].dtype == (i == 2 ? DType::I64 : DType::F64),
                    "Adam rate step result type");
            continue;
        }
        if (n.op == "adam_leaf") {
            require(
                n.dtype == DType::F32 && n.inputs.size() == 10 && n.results.size() == 3 &&
                    !n.indexing && n.attributes.empty() && n.offset == 0 && n.strides.empty(),
                "invalid Adam leaf operation");
            for (size_t i = 0; i < 4; ++i) {
                const auto &input = p.nodes[n.inputs[i]];
                require(
                    input.dtype == DType::F32 && input.shape == n.shape,
                    "Adam leaf tensor operand shape or element type");
            }
            for (size_t i = 4; i < n.inputs.size(); ++i) {
                const auto &input = p.nodes[n.inputs[i]];
                require(
                    input.dtype == DType::F64 && input.shape.empty(),
                    "Adam leaf rate or correction must be an f64 scalar");
            }
            for (const auto &result : n.results)
                require(
                    result.dtype == DType::F32 && result.shape == n.shape,
                    "Adam leaf result shape or element type");
            continue;
        }
        if (n.op == "loop_index_f64") {
            require(
                n.dtype == DType::F64 && n.shape.empty() && n.inputs.empty() &&
                    n.attributes.empty(),
                "loop element conversion type");
            continue;
        }
        if (scalar64(n.op) && n.op != "constant64") {
            // A scalar operation is written at one width and its operands are that width: the
            // element type a whole-tensor reduction answers (`:op/div_f` divides a gradient by a
            // count) is as much a scalar as the f64 one.
            require(
                (n.dtype == DType::F32 || n.dtype == DType::F64) && n.shape.empty() &&
                    (n.op != "scalar_sqrt" || n.dtype == DType::F64) && n.attributes.empty() &&
                    n.inputs.size() == (n.op == "scalar_neg" || n.op == "scalar_sqrt" ? 1 : 2),
                "scalar arithmetic type or arity");
            for (auto in : n.inputs)
                require(
                    p.nodes[in].dtype == n.dtype && p.nodes[in].shape.empty(),
                    "scalar operand type");
            continue;
        }
        if (n.op == "sum_all" || n.op == "mean_all") {
            // The annotation is the elements' type (design principles 7.3) and the kernel casts
            // its f64 accumulator into it once; the device has the two float widths only.
            require(
                (n.dtype == DType::F32 || n.dtype == DType::F64) && n.shape.empty() &&
                    n.inputs.size() == 1 && p.nodes[n.inputs[0]].dtype == DType::F32,
                "scalar reduction type");
            (void)kernel::reductionAccess(p, n, kernel::IndexExpr(0), kernel::IndexExpr(0));
            continue;
        }
        if (n.op == "sum_bool_all") {
            require(
                n.dtype == DType::I64 && n.shape.empty() && n.inputs.size() == 1 &&
                    p.nodes[n.inputs.front()].dtype == DType::Bool && n.attributes.empty(),
                "bool count type");
            (void)kernel::reductionAccess(p, n, kernel::IndexExpr(0), kernel::IndexExpr(0));
            continue;
        }
        if (n.op == "constant64") {
            require(
                n.dtype == DType::F64 && n.shape.empty() && n.inputs.empty() &&
                    n.attributes.size() == 1,
                "scalar constant type");
            continue;
        }
        if (n.op == "cast_f32") {
            require(
                n.dtype == DType::F32 && n.shape.empty() && n.inputs.size() == 1 &&
                    p.nodes[n.inputs[0]].dtype == DType::F64,
                "scalar conversion type");
            continue;
        }
        if (n.op == "cast_f64" || n.op == "cast_i64_f64") {
            const auto inputType = n.op == "cast_f64" ? DType::F32 : DType::I64;
            require(
                n.dtype == DType::F64 && n.shape.empty() && n.inputs.size() == 1 &&
                    p.nodes[n.inputs.front()].dtype == inputType &&
                    p.nodes[n.inputs.front()].shape.empty(),
                "scalar conversion type");
            continue;
        }
        if (n.op == "cast_bool_f32") {
            require(
                n.dtype == DType::F32 && n.inputs.size() == 1 && n.attributes.empty() &&
                    p.nodes[n.inputs.front()].dtype == DType::Bool &&
                    p.nodes[n.inputs.front()].shape == n.shape,
                "mask conversion type or shape");
            continue;
        }
        if (n.op == "where") {
            require(
                n.dtype == DType::F32 && n.inputs.size() == 3 && n.attributes.empty(),
                "select result type or arity");
            require(
                p.nodes[n.inputs[0]].dtype == DType::Bool &&
                    p.nodes[n.inputs[1]].dtype == n.dtype && p.nodes[n.inputs[2]].dtype == n.dtype,
                "select operand type");
            for (size_t side = 0; side < n.inputs.size(); ++side)
                (void)kernel::pointwiseAddress(p, n, side, kernel::IndexExpr(0));
            continue;
        }
        if (const auto compare = kernel::tensorComparison(n.op)) {
            require(
                n.dtype == DType::Bool && n.inputs.size() == 2 && n.attributes.empty(),
                "comparison result type or arity");
            const auto &lhs = p.nodes[n.inputs[0]], &rhs = p.nodes[n.inputs[1]];
            require(
                lhs.dtype == rhs.dtype &&
                    (lhs.dtype == DType::F32 ||
                     (*compare == kernel::ScalarCompare::Equal && lhs.dtype == DType::I64)),
                "comparison operand type");
            require(n.shape == broadcast(lhs.shape, rhs.shape), "comparison result shape");
            for (size_t side = 0; side < n.inputs.size(); ++side)
                (void)kernel::pointwiseAddress(p, n, side, kernel::IndexExpr(0));
            continue;
        }
        if (n.op == "take") {
            (void)kernel::takeGeometry(p, n);
            continue;
        }
        if (kernel::isCrossEntropyLabelsStage(n.op)) {
            (void)kernel::crossEntropyLabelsGeometry(p, n);
            continue;
        }
        if (n.op == "softmax_grad") {
            (void)kernel::softmaxGradientGeometry(p, n);
            continue;
        }
        if (kernel::layerNormStage(n.op)) {
            (void)kernel::layerNormGeometry(p, n);
            continue;
        }
        const bool view     = n.op == "reindex" || n.op == "reshape";
        const bool position = positional(n.op);
        require(
            position ? n.dtype == DType::I64
                     : n.dtype == DType::F32 || (view && n.dtype == DType::I64),
            "this back end's plans carry f32 tensors and i64 positions or views");
        for (auto in : n.inputs)
            require(p.nodes[in].dtype == (view ? n.dtype : DType::F32), "operand dtype mismatch");
        const bool reduction =
            n.op == "sum_axis" || n.op == "max_axis" || n.op == "mean_axis" || position;
        require(
            elementwise(n.op) || reduction || n.op == "sum_to" || n.op == "reshape" ||
                n.op == "matmul" || n.op == "reindex",
            "unknown operation");
        require(n.inputs.size() == (binary(n.op) || n.op == "matmul" ? 2 : 1), "operation arity");
        if (elementwise(n.op) && n.indexing)
            for (size_t input = 0; input < n.inputs.size(); ++input)
                (void)kernel::pointwiseAddress(p, n, input, kernel::IndexExpr(0));
        const auto &a = p.nodes[n.inputs[0]].shape;
        if (n.op == "reindex") {
            if (n.indexing)
                (void)kernel::coreViewAddress(p, n, kernel::IndexExpr(0));
            else {
                require(n.strides.size() == n.shape.size(), "index map rank");
                if (count) {
                    size_t last = n.offset;
                    for (size_t d = 0; d < n.shape.size(); ++d) {
                        const size_t extent = size_t(n.shape[d] - 1);
                        require(
                            !extent || n.strides[d] <= (SIZE_MAX - last) / extent,
                            "index map address overflow");
                        last += extent * n.strides[d];
                    }
                    require(last < elements(a), "index map outside source domain");
                }
            }
        } else {
            require(n.offset == 0 && n.strides.empty(), "unexpected index map");
        }
        if (unary(n.op))
            require(a == n.shape, "unary result shape");
        if (n.op == "gelu_grad")
            require(a == n.shape && p.nodes[n.inputs[1]].shape == n.shape, "gelu gradient shape");
        else if (binary(n.op))
            require(broadcast(a, p.nodes[n.inputs[1]].shape) == n.shape, "binary result shape");
        if (n.op == "reshape")
            require(elements(a) == count, "reshape element count");
        if (n.op == "matmul") {
            const auto &b = p.nodes[n.inputs[1]].shape;
            require(a.size() >= 2 && b.size() >= 2, "matmul rank");
            auto output = broadcast(Shape(a.begin(), a.end() - 2), Shape(b.begin(), b.end() - 2));
            output.push_back(a[a.size() - 2]);
            output.push_back(b.back());
            require(a.back() == b[b.size() - 2] && n.shape == output, "matmul dimensions");
            kernel::validateMatmulContract(p, n);
            if (extentOnly && n.extentQueriesOnly && n.indexing->checks.empty()) {
                // All declared shape faults have been discharged at this contraction's lowering.
                // Unknown or additional faults keep the execution at its original position.
                const auto *decl  = p.contracts[n.semantic].declaration;
                (*extentOnly)[id] = decl->effect() == core::sem::Effect::Pure && decl->faults &&
                                    std::ranges::all_of(*decl->faults, [](const auto &fault) {
                                        return fault.kind == core::sem::FaultKind::ShapeMismatch;
                                    });
            }
        }
        if (n.op == "sum_to")
            (void)kernel::reductionAccess(p, n, kernel::IndexExpr(0), kernel::IndexExpr(0));
        if (reduction) {
            (void)kernel::reductionAccess(p, n, kernel::IndexExpr(0), kernel::IndexExpr(0));
        }
    }
}

void validate(const Program &p, InputBindings bindings) { validateProgram(p, bindings, nullptr); }

static std::vector<bool> validatedExtentOnlyResults(const Program &p, InputBindings bindings) {
    std::vector<bool> omit(p.nodes.size());
    validateProgram(p, bindings, &omit);
    for (const auto &node : p.nodes)
        for (const auto in : node.inputs)
            omit[in] = false;
    for (const auto output : p.outputs)
        omit[output] = false;
    return omit;
}

void schedule(Program &p, ScheduleOptions options, InputBindings bindings) {
    const auto extentOnly = validatedExtentOnlyResults(p, bindings);
    const size_t count = p.nodes.size();
    std::vector<size_t> users(count), consumer(count, SIZE_MAX), owner(count), groupSize(count, 1);
    std::vector<bool> emptyMeans(count);
    std::iota(owner.begin(), owner.end(), 0);
    for (size_t id = 0; id < count; ++id) {
        emptyMeans[id] = kernel::emptyAxisMean(p, p.nodes[id]);
        for (auto in : p.nodes[id].inputs) {
            ++users[in];
            consumer[in] = id;
        }
    }
    for (size_t id = 0; id < count; ++id)
        if (p.nodes[id].op == "result")
            owner[id] = p.nodes[id].inputs[0];
    // Reverse traversal attaches single-use scalar computations to their consumer.
    // Each dependency carries its own logical index; layouts need not share a domain.
    for (size_t id = count; id-- > 0;) {
        size_t target = consumer[id];
        if (!options.fuseElementwise ||
            std::find(p.outputs.begin(), p.outputs.end(), id) != p.outputs.end() ||
            users[id] != 1 ||
            !((indexedScalar(p.nodes[id].op) &&
               (indexedScalar(p.nodes[target].op) || orderedAxis(p.nodes[target].op))) ||
              (scalar64(p.nodes[id].op) && scalar64(p.nodes[target].op))))
            continue;
        size_t root = owner[target];
        if (emptyMeans[root])
            continue;
        // Ordered reductions expose only output-row parallelism. Keep expensive
        // math in its pointwise stage unless at least 64 warps of rows exist.
        // A few output warps leave most SMs idle while serializing math over
        // the reduction axis (observed on both RTX 4060 Ti and RTX 3090).
        // Cheap producer chains can still fuse on either side of this boundary.
        const auto &op = p.nodes[id].op;
        if (orderedAxis(p.nodes[root].op) && elements(p.nodes[root].shape) < 2048 &&
            (op == "exp" || op == "log" || op == "sqrt" || op == "rsqrt" || op == "gelu" ||
             op == "gelu_grad"))
            continue;
        if (groupSize[root] == 64)
            continue;
        owner[id] = root;
        ++groupSize[root];
    }
    // Attach one ordered reduction to a same-domain pointwise epilogue. Domain
    // changes and multiple reductions stay separate, avoiding recomputation.
    for (size_t id = count; id-- > 0;) {
        if (!options.fuseElementwise || emptyMeans[id] ||
            !kernel::orderedReduction(p.nodes[id].op) || users[id] != 1 ||
            std::find(p.outputs.begin(), p.outputs.end(), id) != p.outputs.end())
            continue;
        const size_t root = owner[consumer[id]];
        if (root == id || groupSize[root] + groupSize[id] > 64)
            continue;
        bool compatible = true;
        for (size_t member = 0; member < count; ++member)
            if (owner[member] == root && !orderedEpilogue(p, id, p.nodes[member]))
                compatible = false;
        if (!compatible)
            continue;
        for (auto &group : owner)
            if (group == id)
                group = root;
        groupSize[root] += groupSize[id];
    }
    p.launches.clear();
    for (size_t id = 0; id < count; ++id) {
        if (extentOnly[id] || p.nodes[id].op == "input" || p.nodes[id].op == "literal_f32" ||
            owner[id] != id)
            continue;
        Launch launch{
            .node     = id,
            .elements = elements(p.nodes[id].shape),
            .name     = "tiles_" + std::to_string(id)};
        for (size_t member = 0; member < count; ++member)
            if (owner[member] == id)
                launch.members.push_back(member);
        if (p.nodes[id].results.empty())
            launch.outputs = {id};
        else {
            launch.outputs.assign(p.nodes[id].results.size(), SIZE_MAX);
            for (auto member : launch.members)
                if (p.nodes[member].op == "result") {
                    auto &output = launch.outputs.at(size_t(p.nodes[member].attributes[0]));
                    require(output == SIZE_MAX, "duplicate result projection");
                    output = member;
                }
            require(
                std::find(launch.outputs.begin(), launch.outputs.end(), SIZE_MAX) ==
                    launch.outputs.end(),
                "missing result projection");
        }
        launch.implementation = "standard";
        const auto &n         = p.nodes[id];
        if (emptyMeans[id]) {
            launch.implementation = "empty_axis_mean_fault";
            launch.gridX          = gridStrideBlocks(p, launch);
        }
        if (n.op == "take") {
            launch.implementation = "take";
            launch.gridX          = gridStrideBlocks(p, launch);
        }
        if (n.op == "adam_leaf") {
            launch.implementation = "adam_leaf";
            launch.gridX          = gridStrideBlocks(p, launch);
        }
        if (n.op == "adam_rates_step") {
            launch.implementation = "adam_rates_step";
            launch.blockX         = 1;
        }
        if (kernel::isCrossEntropyLabelsStage(n.op)) {
            launch.implementation = "cross_entropy_labels";
            launch.blockX         = n.op == "ce_labels_mean" ? 1 : 256;
            launch.gridX          = gridStrideBlocks(p, launch);
        }
        if (n.op == "softmax_grad") {
            launch.implementation = "softmax_grad";
            launch.gridX          = gridStrideBlocks(p, launch);
        }
        if (kernel::layerNormStage(n.op)) {
            launch.implementation = "layer_norm";
            launch.gridX          = gridStrideBlocks(p, launch);
        }
        constexpr auto mixed =
            core::sem::kReassociate | core::sem::kChangePrecision | core::sem::kFiniteMath;
        if (options.libraryMatmul && n.op == "matmul" && launch.elements) {
            if ((n.permissions & mixed) == mixed && p.nodes[n.inputs[0]].shape.back() > 0) {
                launch.implementation = "cublas_bf16";
            } else if (n.allowLibraryMatmul && kernel::canonicalLibraryMatmul(p, n)) {
                launch.implementation = "cublas_f32";
                kernel::configureMatmulLaunch(p, launch);
            }
        }
        if (launch.members.size() > 1 &&
            std::any_of(launch.members.begin(), launch.members.end(), [&](size_t member) {
                return kernel::orderedReduction(p.nodes[member].op);
            })) {
            launch.implementation = "ordered_reduce";
            launch.blockX         = 32;
        }
        if (options.parallelMax && n.op == "max_axis" && parallelMaximum(p, n)) {
            const auto &shape = p.nodes[n.inputs[0]].shape;
            if (size_t(n.attributes[0]) + 1 == shape.size() && shape.back() >= 128)
                launch.implementation = "parallel_max";
        }
        // When both values are observed, keep both stores. With identical iteration
        // domains the same lane computes and stores the producer and its consumer.
        if (options.fuseElementwise && launch.members.size() == 1 && !p.launches.empty()) {
            const auto &previous = p.launches.back();
            if (previous.members.size() == 1 && exportedPointwisePair(p, previous.node, id)) {
                launch.members.insert(launch.members.begin(), previous.node);
                launch.outputs = launch.members;
                p.launches.pop_back();
            }
        }
        p.launches.push_back(std::move(launch));
    }
    if (options.fuseElementwise && options.parallelMax) {
        // Bound the serial fallback cost. Wide, multi-reduction rows measured slower
        // than separate stages when cancellation defeats the exact-sum proof.
        if (const auto region = kernel::rowKernel(p); region && region->orderedElements <= 1024) {
            p.launches = {Launch{
                .node           = p.outputs[0],
                .members        = region->members(),
                .elements       = elements(p.nodes[p.outputs[0]].shape),
                .name           = "tiles_rows",
                .implementation = "row_region",
                .blockX         = 32,
                .gridX          = static_cast<unsigned>(std::min<size_t>(region->rows, 65535)),
                .outputs        = {p.outputs[0]}}};
        }
    }
    planStorage(p, bindings);
}

void planStorage(Program &p, InputBindings bindings) {
    const size_t count = p.nodes.size();
    const auto life    = lifetimes(p);
    p.storage          = {};
    p.storage.slots.assign(count, SIZE_MAX);
    std::vector<size_t> order;
    for (size_t id = 0; id < count; ++id)
        if (life[id].materialized && !p.nodes[id].resident)
            order.push_back(id);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return life[a].begin < life[b].begin;
    });
    std::vector<size_t> until;
    for (auto id : order) {
        size_t bytes    = std::max(size_t(1), camel::tiles::bytes(p.nodes[id]));
        size_t selected = SIZE_MAX;
        if (life[id].adamDonor != SIZE_MAX) {
            selected = p.storage.slots[life[id].adamDonor];
        } else {
            for (size_t slot = 0; slot < until.size(); ++slot)
                if (until[slot] < life[id].begin && p.storage.bytes[slot] >= bytes &&
                    (selected == SIZE_MAX || p.storage.bytes[slot] < p.storage.bytes[selected]))
                    selected = slot;
        }
        if (selected == SIZE_MAX) {
            selected = until.size();
            until.push_back(0);
            p.storage.bytes.push_back(bytes);
        }
        until[selected]     = life[id].end;
        p.storage.slots[id] = selected;
    }
    validatePlan(p, bindings);
}

std::optional<CaptureStoragePlan> planCaptureStorage(
    const Program &p, std::span<const size_t> inputs, size_t (*capacityFor)(size_t)) {
    std::optional<CaptureStoragePlan> alternate;
    for (const auto id : inputs) {
        if (id == SIZE_MAX)
            continue;
        const auto &node = p.nodes.at(id);
        const auto slot  = p.storage.slots.at(id);
        if (node.op != "input" || node.resident || node.shape.empty() || !hostData(node) ||
            slot == SIZE_MAX || bytes(node) == 0)
            continue;
        const auto &slots = alternate ? alternate->storage.slots : p.storage.slots;
        std::vector<size_t> later;
        size_t allocation = 0;
        for (size_t other = 0; other < slots.size(); ++other) {
            if (other == id || slots[other] != slot)
                continue;
            later.push_back(other);
            allocation = std::max(allocation, bytes(p.nodes[other]));
        }
        if (later.empty() || capacityFor(allocation) >= bytes(node))
            continue;
        if (!alternate)
            alternate.emplace(CaptureStoragePlan{.storage = p.storage});
        auto &storage = alternate->storage;
        for (const auto other : later)
            storage.slots[other] = storage.bytes.size();
        storage.bytes.push_back(std::max<size_t>(1, allocation));
        alternate->retainedInputs.push_back(id);
    }
    // Moving later occupants as a group preserves their order and any explicit donation
    // relation. The captured input is the only occupant left in its original allocation.
    if (alternate)
        validatePlan(p, InputBindings::Required, &alternate->storage);
    return alternate;
}

void validatePlan(const Program &p, InputBindings bindings, const StoragePlan *alternate) {
    const auto extentOnly = validatedExtentOnlyResults(p, bindings);
    const auto &storage = alternate ? *alternate : p.storage;
    require(storage.slots.size() == p.nodes.size(), "storage mapping size");
    std::vector<size_t> stageOf(p.nodes.size(), SIZE_MAX);
    // Each value belongs to one stage, and only uses within that stage count here.
    std::vector<size_t> internalUses(p.nodes.size());
    for (size_t i = 0; i < p.nodes.size(); ++i)
        if (p.nodes[i].op == "input" || p.nodes[i].op == "literal_f32")
            stageOf[i] = 0;
    for (size_t stage = 0; stage < p.launches.size(); ++stage) {
        const auto &launch = p.launches[stage];
        require(
            launch.node < p.nodes.size() && !launch.members.empty() &&
                std::find(launch.members.begin(), launch.members.end(), launch.node) !=
                    launch.members.end(),
            "invalid stage root");
        require(launch.elements == elements(p.nodes[launch.node].shape), "launch extent");
        const auto &producer = p.nodes[launch.node];
        const bool multiple  = !producer.results.empty();
        if (multiple) {
            require(
                launch.outputs.size() == producer.results.size() &&
                    launch.members.size() == launch.outputs.size() + 1 &&
                    launch.members.front() == launch.node,
                "multi-result stage arity");
            for (size_t i = 0; i < launch.outputs.size(); ++i) {
                const auto output = launch.outputs[i];
                require(output < p.nodes.size(), "invalid stage output");
                const auto &result = p.nodes[output];
                require(
                    result.op == "result" && result.inputs.size() == 1 &&
                        result.inputs.front() == launch.node && result.attributes.size() == 1 &&
                        result.attributes.front() == static_cast<int64_t>(i) &&
                        std::find(launch.members.begin(), launch.members.end(), output) !=
                            launch.members.end(),
                    "stage result projection mismatch");
            }
        } else {
            require(launch.members.back() == launch.node, "invalid stage root");
            if (launch.outputs.size() == 2) {
                require(
                    launch.implementation == "standard" && launch.outputs == launch.members &&
                        exportedPointwisePair(p, launch.outputs.front(), launch.node),
                    "invalid exported pointwise pair");
            } else {
                require(
                    launch.outputs.size() == 1 && launch.outputs.front() == launch.node,
                    "stage output mismatch");
            }
        }
        require(
            launch.implementation == "standard" || launch.implementation == "parallel_max" ||
                launch.implementation == "ordered_reduce" ||
                launch.implementation == "row_region" || launch.implementation == "cublas_bf16" ||
                launch.implementation == "cublas_f32" || launch.implementation == "take" ||
                launch.implementation == "cross_entropy_labels" ||
                launch.implementation == "adam_leaf" ||
                launch.implementation == "adam_rates_step" ||
                launch.implementation == "softmax_grad" || launch.implementation == "layer_norm" ||
                launch.implementation == "empty_axis_mean_fault",
            "unknown implementation");
        require(
            kernel::emptyAxisMean(p, producer) ==
                (launch.implementation == "empty_axis_mean_fault"),
            "empty mean requires its own fault stage");
        if (launch.implementation == "empty_axis_mean_fault")
            require(
                launch.members.size() == 1 && launch.blockX == 256 && launch.blockY == 1 &&
                    launch.gridY == 1 && launch.gridX == gridStrideBlocks(p, launch),
                "invalid empty mean fault launch geometry");
        require(
            (producer.op == "take") == (launch.implementation == "take"),
            "take requires its own stage");
        if (producer.op == "take")
            require(
                launch.members.size() == 1 && launch.blockX == 256 && launch.blockY == 1 &&
                    launch.gridY == 1 && launch.gridX == gridStrideBlocks(p, launch),
                "invalid take launch geometry");
        require(
            kernel::isCrossEntropyLabelsStage(producer.op) ==
                (launch.implementation == "cross_entropy_labels"),
            "class-label loss requires its own stages");
        if (kernel::isCrossEntropyLabelsStage(producer.op))
            require(
                launch.members.size() == 1 &&
                    launch.blockX == (producer.op == "ce_labels_mean" ? 1u : 256u) &&
                    launch.blockY == 1 && launch.gridY == 1 &&
                    launch.gridX == gridStrideBlocks(p, launch),
                "invalid class-label loss launch geometry");
        require(
            (producer.op == "adam_leaf") == (launch.implementation == "adam_leaf"),
            "Adam leaf requires its own stage");
        require(
            (producer.op == "adam_rates_step") == (launch.implementation == "adam_rates_step"),
            "Adam rate step requires its own stage");
        if (producer.op == "adam_rates_step")
            require(
                launch.blockX == 1 && launch.blockY == 1 && launch.gridX == 1 && launch.gridY == 1,
                "invalid Adam rate step launch geometry");
        require(
            (producer.op == "softmax_grad") == (launch.implementation == "softmax_grad"),
            "softmax gradient requires its own stage");
        if (producer.op == "softmax_grad")
            require(
                launch.members.size() == 1 && launch.blockX == 256 && launch.blockY == 1 &&
                    launch.gridY == 1 && launch.gridX == gridStrideBlocks(p, launch),
                "invalid softmax gradient launch geometry");
        require(
            kernel::layerNormStage(producer.op).has_value() ==
                (launch.implementation == "layer_norm"),
            "layer_norm requires its own stage");
        if (launch.implementation == "layer_norm")
            require(
                launch.members.size() == 1 && launch.blockX == 256 && launch.blockY == 1 &&
                    launch.gridY == 1 && launch.gridX == gridStrideBlocks(p, launch),
                "invalid layer_norm launch geometry");
        if (producer.op == "adam_leaf")
            require(
                launch.blockX == 256 && launch.blockY == 1 && launch.gridY == 1 &&
                    launch.gridX == gridStrideBlocks(p, launch),
                "invalid Adam leaf launch geometry");
        if (launch.implementation == "cublas_bf16") {
            // The mixed GEMM is the one computation the compiler moves to a lower precision on its
            // own, so its refusal names the permission the node is missing instead of saying "mixed
            // GEMM permissions".
            constexpr auto mixed =
                core::sem::kReassociate | core::sem::kChangePrecision | core::sem::kFiniteMath;
            require(p.nodes[launch.node].op == "matmul", "cublas_bf16 stage is not a matmul");
            const auto permissions = core::sem::PermissionMask(p.nodes[launch.node].permissions);
            const auto missing =
                core::sem::PermissionMask(mixed & ~uint32_t(permissions));
            if (missing != core::sem::kNoPermissions)
                invalidPlan(
                    "cublas_bf16 needs " + core::sem::permissionsText(mixed) +
                    " on the matmul node and is missing " + core::sem::permissionsText(missing));
        }
        if (launch.implementation == "cublas_f32") {
            require(
                producer.allowLibraryMatmul && kernel::canonicalLibraryMatmul(p, producer) &&
                    launch.members.size() == 1,
                "cublas_f32 needs an eligible row-major matmul with library accumulation order");
            Launch canonical{.node = launch.node};
            kernel::configureMatmulLaunch(p, canonical);
            require(
                launch.blockX == canonical.blockX && launch.blockY == canonical.blockY &&
                    launch.gridX == canonical.gridX && launch.gridY == canonical.gridY,
                "invalid cublas_f32 fallback launch geometry");
        }
        if (launch.implementation == "row_region") {
            const auto region = kernel::rowKernel(p);
            require(
                region && p.launches.size() == 1 && launch.members == region->members() &&
                    launch.blockX == 32 && launch.blockY == 1 && launch.gridY == 1 &&
                    launch.gridX == std::min<size_t>(region->rows, 65535),
                "invalid row region plan");
        }
        size_t reduction = SIZE_MAX, reductions = 0;
        for (auto member : launch.members)
            if (member < p.nodes.size() && kernel::orderedReduction(p.nodes[member].op)) {
                reduction = member;
                ++reductions;
            }
        if (launch.implementation == "ordered_reduce") {
            require(
                reductions == 1 && launch.blockX == 32 && launch.blockY == 1 &&
                    launch.members.size() > 1,
                "ordered reduction operation or block");
            for (auto member : launch.members)
                if (member > reduction)
                    require(
                        member < p.nodes.size() && orderedEpilogue(p, reduction, p.nodes[member]),
                        "ordered reduction epilogue domain");
        }
        if (launch.implementation == "parallel_max") {
            const auto &root = p.nodes[launch.node];
            require(
                root.op == "max_axis" && launch.members.size() == 1,
                "parallel maximum operation");
            require(parallelMaximum(p, root), "parallel maximum lacks a compatible reduction law");
            const auto &shape = p.nodes[root.inputs[0]].shape;
            require(
                size_t(root.attributes[0]) + 1 == shape.size() && shape.back() >= 128 &&
                    launch.blockX == 256 && launch.blockY == 1,
                "parallel maximum domain or block");
        }
        require(
            launch.blockX > 0 && launch.blockY > 0 && launch.blockX <= 1024 &&
                launch.blockY <= 1024 / launch.blockX && launch.gridX > 0 &&
                launch.gridX <= 2147483647 && launch.gridY > 0 && launch.gridY <= 65535,
            "launch dimensions");
        for (auto id : launch.members) {
            require(
                id < p.nodes.size() && stageOf[id] == SIZE_MAX,
                "duplicate/invalid scheduled value");
            require(
                id == launch.node || !kernel::emptyAxisMean(p, p.nodes[id]),
                "empty mean cannot be fused into another stage");
            require(
                multiple || launch.implementation == "row_region" || launch.members.size() == 1 ||
                    (indexedScalar(p.nodes[id].op) && indexedScalar(p.nodes[launch.node].op)) ||
                    (launch.implementation == "ordered_reduce" &&
                     (id == reduction || indexedScalar(p.nodes[id].op))) ||
                    (scalar64(p.nodes[id].op) && scalar64(p.nodes[launch.node].op)),
                "invalid fused domain");
            for (auto in : p.nodes[id].inputs) {
                require(
                    stageOf[in] != SIZE_MAX && stageOf[in] <= stage + 1,
                    "unscheduled dependency");
                require(
                    (multiple && in == launch.node) || stageOf[in] == stage + 1 ||
                        storage.slots[in] != SIZE_MAX || p.nodes[in].resident ||
                        p.nodes[in].op == "literal_f32",
                    "register value escapes stage");
                if (stageOf[in] == stage + 1)
                    ++internalUses[in];
            }
            stageOf[id] = stage + 1;
        }
        for (auto id : launch.members)
            require(
                multiple || launch.implementation == "row_region" || id == launch.node ||
                    internalUses[id] == 1,
                "fused value must have one use");
    }
    for (size_t id = 0; id < stageOf.size(); ++id)
        require(stageOf[id] != SIZE_MAX || extentOnly[id], "unscheduled value");
    const auto life = lifetimes(p);
    for (auto output : p.outputs)
        require(life[output].materialized, "output has no materialized result");
    std::vector<std::vector<size_t>> occupants(storage.bytes.size());
    for (size_t id = 0; id < p.nodes.size(); ++id) {
        size_t slot = storage.slots[id];
        if (p.nodes[id].resident) {
            require(slot == SIZE_MAX, "borrowed input has writable allocation");
            continue;
        }
        if (!life[id].materialized) {
            require(slot == SIZE_MAX, "register-only value has allocation");
            continue;
        }
        require(
            slot < storage.bytes.size() && storage.bytes[slot] >= bytes(p.nodes[id]),
            "undersized/missing allocation");
        for (auto other : occupants[slot])
            require(
                life[id].end < life[other].begin || life[other].end < life[id].begin ||
                    life[id].adamDonor == other,
                "overlapping buffer lifetimes");
        occupants[slot].push_back(id);
    }
}

std::string inspect(const Program &p, InputBindings bindings) {
    validatePlan(p, bindings);
    size_t logicalBytes = 0, allocatedBytes = 0, materialized = 0;
    size_t borrowedBytes = 0, borrowedInputs = 0;
    for (const auto &n : p.nodes)
        logicalBytes += bytes(n);
    for (const auto &n : p.nodes)
        if (n.resident) {
            borrowedBytes += bytes(n);
            ++borrowedInputs;
            ++materialized;
        }
    for (auto bytes : p.storage.bytes)
        allocatedBytes += bytes;
    for (auto slot : p.storage.slots)
        materialized += slot != SIZE_MAX;
    std::ostringstream out;
    out << "{\"schema\":1,\"values\":" << p.nodes.size() << ",\"kernels\":" << p.launches.size()
        << ",\"materialized_values\":" << materialized
        << ",\"allocations\":" << p.storage.bytes.size() << ",\"logical_bytes\":" << logicalBytes
        << ",\"allocated_bytes\":" << allocatedBytes << ",\"borrowed_inputs\":" << borrowedInputs
        << ",\"borrowed_bytes\":" << borrowedBytes << ",\"stages\":[";
    for (size_t i = 0; i < p.launches.size(); ++i) {
        if (i)
            out << ',';
        const auto &s = p.launches[i];
        out << "{\"output\":" << s.node << ",\"implementation\":\"" << s.implementation
            << "\",\"members\":[";
        for (size_t j = 0; j < s.members.size(); ++j) {
            if (j)
                out << ',';
            out << s.members[j];
        }
        out << "],\"outputs\":[";
        for (size_t j = 0; j < s.outputs.size(); ++j) {
            if (j)
                out << ',';
            out << s.outputs[j];
        }
        out << "]}";
    }
    out << "],\"outputs\":[";
    for (size_t i = 0; i < p.outputs.size(); ++i) {
        if (i)
            out << ',';
        out << p.outputs[i];
    }
    out << "],\"graph_fact_instances\":" << p.graphFactInstances
        << ",\"specialized_instances\":" << p.specializedInstances << ",\"numeric_permissions\":[";
    for (size_t i = 0; i < p.nodes.size(); ++i) {
        if (i)
            out << ',';
        out << static_cast<unsigned>(p.nodes[i].permissions);
    }
    out << "],\"indexed_nodes\":[";
    bool firstIndexed = true;
    for (size_t i = 0; i < p.nodes.size(); ++i) {
        if (!p.nodes[i].indexing)
            continue;
        if (!firstIndexed)
            out << ',';
        firstIndexed = false;
        out << i;
    }
    out << "],\"operator_contracts\":[";
    for (size_t i = 0; i < p.contracts.size(); ++i) {
        if (i)
            out << ',';
        const auto &contract = p.contracts[i];
        out << "{\"identity\":"
            << std::quoted(contract.key ? contract.key->toString() : contract.uri)
            << ",\"declared\":" << (contract.key ? "true" : "false") << ",\"numeric\":"
            << std::quoted(
                   core::sem::numericClassName(
                       contract.declaration ? contract.declaration->numeric.cls
                                            : core::sem::NumericClass::Opaque));
        if (contract.declaration &&
            contract.declaration->numeric.cls == core::sem::NumericClass::Bounded)
            out << ",\"ulp_bound\":" << contract.declaration->numeric.ulpBound;
        out << '}';
    }
    out << "]}";
    return out.str();
}
} // namespace camel::tiles
