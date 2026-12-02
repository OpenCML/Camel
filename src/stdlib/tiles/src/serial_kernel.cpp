// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Structured per-output loops, fused scalar DAGs and canonical serial reductions.

#include "tiles/internal/kernel_ir.h"
#include "tiles/program.h"
#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace camel::tiles::kernel {
namespace {
IndexExpr broadcast(const Shape &input, const Shape &output, const IndexExpr &at) {
    if (input == output)
        return at;
    if (input.size() > output.size())
        throw std::runtime_error("invalid broadcast rank");
    size_t inStride = 1, outStride = 1;
    IndexExpr result(0);
    for (size_t d = output.size(); d-- > 0;) {
        if (d >= output.size() - input.size()) {
            const auto j = d - (output.size() - input.size());
            if (input[j] != 1 && input[j] != output[d])
                throw std::runtime_error("invalid broadcast shape");
            if (input[j] > 1)
                result = result +
                         ((at / IndexExpr(outStride)) % IndexExpr(input[j])) * IndexExpr(inStride);
            inStride *= std::max<int64_t>(input[j], 1);
        }
        outStride *= std::max<int64_t>(output[d], 1);
    }
    return result;
}
IndexExpr mapped(const Node &n, const IndexExpr &at) {
    IndexExpr result(n.offset);
    size_t stride = 1;
    for (size_t d = n.shape.size(); elements(n.shape) && d-- > 0;) {
        result =
            result + ((at / IndexExpr(stride)) % IndexExpr(n.shape[d])) * IndexExpr(n.strides[d]);
        stride *= n.shape[d];
    }
    return result;
}
bool narrow(ScalarType type) { return type == ScalarType::F16 || type == ScalarType::BF16; }
class Lowerer {
    const Program &p;
    const Launch &launch;
    size_t next = 0;

  public:
    size_t reduction = SIZE_MAX;
    Lowerer(const Program &program, const Launch &stage) : p(program), launch(stage) {}
    std::string name() { return "k_value" + std::to_string(next++); }
    ScalarExpr bind(Block &body, ScalarExpr expr) {
        auto id = name();
        body.push_back(ScalarBinding{id, expr});
        return ScalarExpr::symbol(id, expr.type());
    }
    ScalarExpr load(Block &body, size_t input, const IndexExpr &at) {
        const auto id = name();
        const ScalarType type(p.nodes[input].dtype);
        body.push_back(Load{id, {input, at, Predicate(true)}, ScalarValue{type, 0}});
        // A narrow element is read at its own two bytes and computed with as an f32: the widening
        // loses nothing (a bf16 or f16 is the top or low half of its f32), and the only rounding the
        // program performs is the one the store back into the element type does.
        if (narrow(type)) {
            const auto wide = name();
            body.push_back(
                ScalarBinding{wide, ScalarExpr::cast(DType::F32, ScalarExpr::symbol(id, type))});
            return ScalarExpr::symbol(wide, ScalarType::F32);
        }
        return ScalarExpr::symbol(id, type);
    }
    bool member(size_t id) const {
        return std::find(launch.members.begin(), launch.members.end(), id) != launch.members.end();
    }
    bool contract(const Node &n) const {
        if (!(n.permissions & core::sem::kContract) || n.semantic >= p.contracts.size())
            return false;
        const auto *decl = p.contracts[n.semantic].declaration;
        return decl && decl->numeric.cls == core::sem::NumericClass::CorrectlyRounded &&
               decl->numeric.compute == core::type::TypeCode::Float32 &&
               (decl->numeric.sensitiveTo & core::sem::kContract);
    }
    IndexExpr operand(const Node &n, size_t side, const IndexExpr &at) {
        if (n.indexing && (elementwise(n.op) || tensorComparison(n.op)))
            return pointwiseAddress(p, n, side, at);
        if (n.op == "reindex" && n.indexing)
            return coreViewAddress(p, n, at);
        return n.op == "reindex"   ? mapped(n, at)
               : n.op == "reshape" ? at
                                   : broadcast(p.nodes[n.inputs.at(side)].shape, n.shape, at);
    }
    ScalarExpr value(Block &body, size_t id, const IndexExpr &at) {
        if (id == reduction)
            return ScalarExpr::symbol("k_reduced", DType::F32);
        if (!member(id))
            return load(body, id, at);
        const auto &n         = p.nodes[id];
        const auto coordinate = name();
        body.push_back(IndexBinding{coordinate, at});
        const auto q = IndexExpr::variable(coordinate);
        auto input   = [&](size_t side) {
            return value(body, n.inputs.at(side), operand(n, side, q));
        };
        if (const auto comparison = tensorComparison(n.op)) {
            const auto lhs = input(0), rhs = input(1);
            const auto mask = name();
            body.push_back(ScalarBinding{mask, ScalarExpr::literal(ScalarValue::boolean(false))});
            body.push_back(
                Conditional{
                    ScalarPredicate{*comparison, lhs, rhs},
                    {Assignment{mask, ScalarExpr::literal(ScalarValue::boolean(true))}}});
            return ScalarExpr::symbol(mask, DType::Bool);
        }
        // Keep lexical permission checks on both nodes of a contracted multiply/add.
        if (n.op == "add" && contract(n))
            for (size_t side = 0; side < 2; ++side) {
                const auto productId = n.inputs[side];
                const auto &product  = p.nodes[productId];
                if (product.op != "multiply" || !member(productId) || !contract(product))
                    continue;
                const auto atProduct = operand(n, side, q);
                auto a = value(body, product.inputs[0], operand(product, 0, atProduct));
                auto b = value(body, product.inputs[1], operand(product, 1, atProduct));
                auto c = input(1 - side);
                return bind(body, ScalarExpr::apply(ScalarOp::Fma, {a, b, c}));
            }
        const bool narrowResult = narrow(ScalarType(n.dtype));
        const auto computeType  = narrowResult ? DType::F32 : n.dtype;
        auto expr = elementwiseExpression(n.op, computeType).substitute("a", input(0));
        if (n.inputs.size() == 2)
            expr = expr.substitute("b", input(1));
        // A narrow node's value is the element the graph holds, not the f32 that computed it:
        // rounding here, where the value is written down, keeps a fused program from carrying
        // precision the graph's own values do not have.
        if (narrowResult)
            expr = ScalarExpr::cast(ScalarType::F32, ScalarExpr::cast(ScalarType(n.dtype), expr));
        return bind(body, std::move(expr));
    }
};
} // namespace
KernelBody serialBody(const Program &p, Launch &launch) {
    const auto &root   = p.nodes.at(launch.node);
    const size_t count = elements(root.shape);
    KernelBody kernel;
    for (size_t i = 0; i < p.nodes.size(); ++i)
        kernel.buffers.push_back(
            {MemorySpace::Global,
             p.nodes[i].dtype,
             i,
             elements(p.nodes[i].shape),
             i == launch.node});
    Lowerer lower(p, launch);
    const auto row = IndexExpr::variable("k_row"), r = IndexExpr::variable("k_r");
    Block body;
    const Node *reducer = &root;
    if (launch.implementation == "ordered_reduce") {
        for (auto member : launch.members)
            if (p.nodes[member].op == "sum_axis" || p.nodes[member].op == "mean_axis") {
                lower.reduction = member;
                reducer         = &p.nodes[member];
            }
        if (lower.reduction == SIZE_MAX)
            throw std::runtime_error("missing ordered reducer");
    }
    const auto &op    = reducer->op;
    ScalarExpr result = ScalarExpr::literal(ScalarValue::f32(0));
    if (op == "constant64") {
        result = ScalarExpr::literal({DType::F64, static_cast<uint64_t>(root.attributes.at(0))});
    } else if (op == "argmax_axis" || op == "argmin_axis") {
        // Two slots: the extreme value decides, and the position is the loop index itself. The
        // index goes into an i64 slot unchanged -- no arithmetic is applied to it -- so a tie keeps
        // the earlier position (strict comparison) and an empty domain stays the caller's fault.
        const auto access  = reductionAccess(p, *reducer, row, r);
        const auto width   = access.count;
        const auto &at     = access.address;
        const bool maximum = op == "argmax_axis";
        const auto best    = ScalarExpr::symbol("k_best", DType::F32);
        const auto element = ScalarExpr::symbol("k_x", DType::F32);
        body.push_back(ScalarBinding{
            "k_best", ScalarExpr::literal({DType::F32, maximum ? 0xff800000ULL : 0x7f800000ULL})});
        body.push_back(ScalarBinding{"k_pos", ScalarExpr::literal(ScalarValue::i64(-1))});
        Block terms;
        const auto input = lower.reduction == SIZE_MAX ? lower.load(terms, reducer->inputs[0], at)
                                                      : lower.value(terms, reducer->inputs[0], at);
        terms.push_back(ScalarBinding{"k_x", ScalarExpr::cast(DType::F32, input)});
        Block update;
        update.push_back(Assignment{"k_best", element});
        update.push_back(Assignment{
            "k_pos", ScalarExpr::fromIndex(IndexExpr::variable("k_r"), ScalarType::I64)});
        terms.push_back(Conditional{
            ScalarPredicate{ScalarCompare::Less, maximum ? best : element, maximum ? element : best},
            std::move(update),
            {}});
        body.push_back(Loop{"k_r", IndexExpr(0), IndexExpr(width), 1, std::move(terms)});
        result = ScalarExpr::symbol("k_pos", ScalarType::I64);
    } else if (op == "sum_bool_all") {
        const auto access = reductionAccess(p, root, row, r);
        body.push_back(ScalarBinding{"k_count", ScalarExpr::literal(ScalarValue::i64(0))});
        result = ScalarExpr::symbol("k_count", DType::I64);
        Block terms;
        const auto selected = lower.load(terms, root.inputs.front(), access.address);
        terms.push_back(Assignment{"k_count", ScalarExpr::countTrue(result, selected)});
        body.push_back(Loop{"k_r", IndexExpr(0), IndexExpr(access.count), 1, std::move(terms)});
    } else if (
        op == "sum_axis" || op == "mean_axis" || op == "max_axis" || op == "sum_all" ||
        op == "mean_all" || op == "sum_to") {
        const auto access = reductionAccess(p, *reducer, row, r);
        const auto width  = access.count;
        const auto &at    = access.address;
        const auto dtype  = (op == "max_axis" || op == "sum_to") ? DType::F32 : DType::F64;
        const auto acc    = ScalarExpr::symbol("k_acc", dtype);
        body.push_back(
            ScalarBinding{
                "k_acc",
                ScalarExpr::literal({dtype, op == "max_axis" ? 0xff800000ULL : 0})});
        Block terms;
        const auto input = lower.reduction == SIZE_MAX ? lower.load(terms, reducer->inputs[0], at)
                                                       : lower.value(terms, reducer->inputs[0], at);
        terms.push_back(
            Assignment{
                "k_acc",
                ScalarExpr::apply(
                    op == "max_axis" ? ScalarOp::Maximum : ScalarOp::Add,
                    {acc, ScalarExpr::cast(dtype, input)})});
        body.push_back(Loop{"k_r", IndexExpr(0), IndexExpr(width), 1, std::move(terms)});
        result = acc;
        if (op == "mean_axis" || op == "mean_all")
            result = ScalarExpr::apply(
                ScalarOp::Divide,
                {result, ScalarExpr::literal(ScalarValue::f64(static_cast<double>(width)))});
        result = ScalarExpr::cast(reducer->dtype, result);
        if (lower.reduction != SIZE_MAX) {
            body.push_back(ScalarBinding{"k_reduced", result});
            result = lower.value(body, launch.node, row);
        }
    } else
        result = lower.value(body, launch.node, row);
    // The store is the one rounding boundary of the whole program: the value the arithmetic computed
    // is held in an f32, and a narrow element type takes it once, ties to even, here and nowhere else.
    if (narrow(ScalarType(root.dtype)) && result.type() != ScalarType(root.dtype))
        result = ScalarExpr::cast(ScalarType(root.dtype), result);
    body.push_back(Store{{launch.node, row, Predicate(true)}, result});
    launch.blockX = launch.implementation == "ordered_reduce" ? 32
                    : (root.dtype == DType::F64 || root.op == "cast_f32" || root.op == "cast_f64" ||
                       root.op == "sum_all" || root.op == "mean_all" || root.op == "sum_bool_all")
                        ? 1
                        : 256;
    launch.gridX  = static_cast<unsigned>(
        std::clamp<size_t>((count + launch.blockX - 1) / launch.blockX, 1, 65535));
    const auto begin =
        IndexExpr::variable("block_x") * IndexExpr(launch.blockX) + IndexExpr::variable("thread_x");
    kernel.statements.push_back(
        Loop{
            "k_row",
            begin,
            IndexExpr(count),
            size_t(launch.blockX) * launch.gridX,
            std::move(body)});
    validateBody(kernel);
    return kernel;
}

size_t launchWorkItems(const Program &p, const Launch &launch) {
    const auto &root = p.nodes.at(launch.node);
    // A zero-width take still has to check every index in its first dimension.
    return root.op == "take" ? std::max(launch.elements, static_cast<size_t>(root.shape.at(0)))
                             : launch.elements;
}

KernelBody takeBody(const Program &p, Launch &launch) {
    const auto &root     = p.nodes.at(launch.node);
    const auto geometry  = takeGeometry(p, root);
    const auto inputRows = static_cast<int64_t>(geometry.inputRows);
    const auto source = root.inputs.at(0), indices = root.inputs.at(1);
    const auto item      = IndexExpr::variable("k_item");
    const auto width     = IndexExpr(geometry.rowWidth);
    const auto row       = geometry.rowWidth ? item / width : item;
    const auto column    = geometry.rowWidth ? item % width : IndexExpr(0);
    const auto zero      = ScalarValue{root.dtype, 0};
    const auto indexZero = ScalarValue::i64(0);
    const auto selected  = ScalarExpr::symbol("k_selected", DType::I64);
    const auto candidate = ScalarExpr::symbol("k_candidate", DType::I64);
    const auto found     = ScalarExpr::symbol("k_found", ScalarType::I32);

    KernelBody kernel;
    kernel.faultSlot = p.nodes.size();
    for (size_t id = 0; id < p.nodes.size(); ++id)
        kernel.buffers.push_back(
            {MemorySpace::Global,
             p.nodes[id].dtype,
             id,
             elements(p.nodes[id].shape),
             id == launch.node});

    // Only the lane that wins the fault slot scans. Its own row is invalid, so no row after it
    // can be the first bad one. The good path does one checked load per element.
    Block readEarlier{
        Load{"k_candidate", {indices, IndexExpr::variable("k_scan"), Predicate(true)}, indexZero},
        CheckedIndex{
            "k_unused_candidate_row",
            candidate,
            inputRows,
            {},
            {Assignment{"k_bad_index", candidate},
             Assignment{"k_found", ScalarExpr::literal(ScalarValue::i32(1))}}}};
    const auto notFound = ScalarExpr::literal(ScalarValue::i32(0));
    ReportFault fault{
        static_cast<uint32_t>(launch.node),
        {ScalarBinding{"k_bad_index", selected},
         ScalarBinding{"k_found", notFound},
         Loop{
             "k_scan",
             IndexExpr(0),
             row,
             1,
             {Conditional{
                 ScalarPredicate{ScalarCompare::Equal, found, notFound},
                 std::move(readEarlier)}}},
         StoreFaultIndex{ScalarExpr::symbol("k_bad_index", DType::I64)}}};

    Block inBounds, otherwise;
    if (geometry.rowWidth) {
        const auto address = IndexExpr::variable("k_source_row") * width + column;
        inBounds           = {
            Load{"k_value", {source, address, Predicate(true)}, zero},
            Store{{launch.node, item, Predicate(true)}, ScalarExpr::symbol("k_value", root.dtype)}};
        otherwise = {
            Conditional{Predicate::equal(column, IndexExpr(0)), {std::move(fault)}},
            Store{{launch.node, item, Predicate(true)}, ScalarExpr::literal(zero)}};
    } else {
        otherwise.push_back(std::move(fault));
    }
    const auto begin =
        IndexExpr::variable("block_x") * IndexExpr(launch.blockX) + IndexExpr::variable("thread_x");
    kernel.statements.push_back(
        Loop{
            "k_item",
            begin,
            IndexExpr(launchWorkItems(p, launch)),
            size_t(launch.blockX) * launch.gridX,
            {Load{"k_selected", {indices, row, Predicate(true)}, indexZero},
             CheckedIndex{
                 "k_source_row",
                 selected,
                 inputRows,
                 std::move(inBounds),
                 std::move(otherwise)}}});
    validateBody(kernel);
    return kernel;
}
} // namespace camel::tiles::kernel
