// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Structured per-output loops, fused scalar DAGs and canonical serial reductions.

#include "tiles/internal/kernel_ir.h"
#include "tiles/program.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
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
    size_t retained  = SIZE_MAX;
    Lowerer(const Program &program, const Launch &stage) : p(program), launch(stage) {}
    std::string name() { return "k_value" + std::to_string(next++); }
    ScalarExpr bind(Block &body, ScalarExpr expr) {
        auto id = name();
        body.push_back(ScalarBinding{id, expr});
        return ScalarExpr::symbol(id, expr.type());
    }
    ScalarExpr load(Block &body, size_t input, const IndexExpr &at) {
        const auto &node = p.nodes[input];
        if (node.op == "literal_f32")
            return ScalarExpr::literal({DType::F32, static_cast<uint64_t>(node.attributes.at(0))});
        const auto id = name();
        const ScalarType type(node.dtype);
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
        if (n.indexing && (elementwise(n.op) || tensorComparison(n.op) || n.op == "where"))
            return pointwiseAddress(p, n, side, at);
        if (n.op == "reindex" && n.indexing)
            return coreViewAddress(p, n, at);
        return n.op == "reindex"   ? mapped(n, at)
               : n.op == "reshape" ? at
                                   : broadcast(p.nodes[n.inputs.at(side)].shape, n.shape, at);
    }
    ScalarExpr value(Block &body, size_t id, const IndexExpr &at) {
        if (id == retained)
            return ScalarExpr::symbol("k_retained", p.nodes[id].dtype);
        if (id == reduction)
            return ScalarExpr::symbol("k_reduced", p.nodes[id].dtype);
        if (!member(id))
            return load(body, id, at);
        const auto &n         = p.nodes[id];
        const auto coordinate = name();
        body.push_back(IndexBinding{coordinate, at});
        const auto q = IndexExpr::variable(coordinate);
        auto input   = [&](size_t side) {
            return value(body, n.inputs.at(side), operand(n, side, q));
        };
        if (n.op == "where") {
            const auto mask = input(0), yes = input(1), no = input(2);
            const auto selected = name();
            body.push_back(ScalarBinding{selected, no});
            body.push_back(
                Conditional{
                    ScalarPredicate{
                        ScalarCompare::Equal,
                        mask,
                        ScalarExpr::literal(ScalarValue::boolean(true))},
                    {Assignment{selected, yes}}});
            return ScalarExpr::symbol(selected, n.dtype);
        }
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
                if (productId == retained || product.op != "multiply" || !member(productId) ||
                    !contract(product))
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
KernelBody kernelBuffers(const Program &p, std::span<const size_t> outputs) {
    KernelBody kernel;
    for (size_t id = 0; id < p.nodes.size(); ++id)
        kernel.buffers.push_back(
            {MemorySpace::Global,
             p.nodes[id].dtype,
             id,
             elements(p.nodes[id].shape),
             std::ranges::find(outputs, id) != outputs.end()});
    return kernel;
}

IndexExpr firstLaneItem(const Launch &launch) {
    return IndexExpr::variable("block_x") * IndexExpr(launch.blockX) +
           IndexExpr::variable("thread_x");
}

ReportFault firstBadIndex(
    size_t source, size_t indices, const IndexExpr &row, ScalarExpr selected, int64_t extent) {
    const auto candidate = ScalarExpr::symbol("k_candidate", DType::I64);
    const auto notFound  = ScalarExpr::literal(ScalarValue::i32(0));
    const auto found     = ScalarExpr::symbol("k_found", ScalarType::I32);
    Block check{
        Load{
            "k_candidate",
            {indices, IndexExpr::variable("k_scan"), Predicate(true)},
            ScalarValue::i64(0)},
        CheckedIndex{
            "k_unused_candidate_row",
            candidate,
            extent,
            {},
            {Assignment{"k_bad_index", candidate},
             Assignment{"k_found", ScalarExpr::literal(ScalarValue::i32(1))}}}};
    // Only the lane that wins the fault slot scans. Its own row is invalid, so no row after it
    // can be the first bad one.
    return {
        static_cast<uint32_t>(source),
        {ScalarBinding{"k_bad_index", std::move(selected)},
         ScalarBinding{"k_found", notFound},
         Loop{
             "k_scan",
             IndexExpr(0),
             row,
             1,
             {Conditional{
                 ScalarPredicate{ScalarCompare::Equal, found, notFound},
                 std::move(check)}}},
         StoreFaultIndex{ScalarExpr::symbol("k_bad_index", DType::I64)}}};
}
} // namespace
KernelBody serialBody(const Program &p, Launch &launch) {
    const auto &root   = p.nodes.at(launch.node);
    const size_t count = elements(root.shape);
    auto kernel        = kernelBuffers(
        p,
        launch.outputs.empty() ? std::span<const size_t>(&launch.node, 1)
                               : std::span<const size_t>(launch.outputs));
    if (launch.implementation == "empty_axis_mean_fault") {
        kernel.faultSlot = p.nodes.size();
        const auto first = firstLaneItem(launch);
        kernel.statements.push_back(
            Conditional{
                Predicate::equal(first, IndexExpr(0)),
                {ReportFault{static_cast<uint32_t>(launch.node), {}}}});
        // The completion will reject the result. Initialize any output lanes for
        // later stages of this submission, which can still execute on the stream.
        if (count) {
            const auto row = IndexExpr::variable("k_row");
            kernel.statements.push_back(
                Loop{
                    "k_row",
                    first,
                    IndexExpr(count),
                    size_t(launch.blockX) * launch.gridX,
                    {Store{
                        {launch.node, row, Predicate(true)},
                        ScalarExpr::literal(ScalarValue{root.dtype, 0})}}});
        }
        validateBody(kernel);
        return kernel;
    }
    Lowerer lower(p, launch);
    const auto row = IndexExpr::variable("k_row"), r = IndexExpr::variable("k_r");
    Block body;
    if (launch.outputs.size() == 2) {
        const auto retained = launch.outputs.front();
        body.push_back(ScalarBinding{"k_retained", lower.value(body, retained, row)});
        lower.retained = retained;
        body.push_back(
            Store{
                {retained, row, Predicate(true)},
                ScalarExpr::symbol("k_retained", p.nodes[retained].dtype)});
    }
    const Node *reducer = &root;
    if (launch.implementation == "ordered_reduce") {
        for (auto member : launch.members)
            if (orderedReduction(p.nodes[member].op)) {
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
    if (launch.implementation == "empty_axis_mean_fault")
        return std::max<size_t>(launch.elements, 1);
    // A zero-width take still has to check every index in its first dimension.
    if (root.op == "take")
        return std::max(launch.elements, static_cast<size_t>(root.shape.at(0)));
    if (root.op == "ce_labels_rows" || root.op == "ce_labels_grad") {
        const auto [rows, classes, labels] = crossEntropyLabelsGeometry(p, root);
        return labels == rows ? std::max<size_t>(rows, 1) : 1;
    }
    if (root.op == "softmax_grad")
        return launch.elements ? launch.elements / root.shape.at(root.attributes.at(0)) : 0;
    if (const auto stage = layerNormStage(root.op)) {
        if (*stage == LayerNormStage::Stats)
            return static_cast<size_t>(root.shape.front());
        if (*stage == LayerNormStage::Forward || *stage == LayerNormStage::GradInput)
            return launch.elements ? launch.elements / elements(p.nodes[root.inputs[1]].shape) : 0;
    }
    return launch.elements;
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
    auto kernel          = kernelBuffers(p, std::span(&launch.node, 1));
    kernel.faultSlot     = p.nodes.size();
    auto fault           = firstBadIndex(launch.node, indices, row, selected, inputRows);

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
    kernel.statements.push_back(
        Loop{
            "k_item",
            firstLaneItem(launch),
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

KernelBody crossEntropyLabelsBody(const Program &p, Launch &launch) {
    const auto &root                   = p.nodes.at(launch.node);
    const auto [rows, classes, labels] = crossEntropyLabelsGeometry(p, root);
    const auto zero                    = ScalarExpr::literal(ScalarValue::f64(0));
    const auto one                     = ScalarExpr::literal(ScalarValue::f64(1));
    const auto batchSize = ScalarExpr::literal(ScalarValue::f64(static_cast<double>(rows)));
    const auto subtract  = [](ScalarExpr lhs, ScalarExpr rhs) {
        return ScalarExpr::apply(ScalarOp::Subtract, {std::move(lhs), std::move(rhs)});
    };
    const auto divide = [](ScalarExpr lhs, ScalarExpr rhs) {
        return ScalarExpr::apply(ScalarOp::Divide, {std::move(lhs), std::move(rhs)});
    };
    const auto row = IndexExpr::variable("k_row");
    auto kernel    = kernelBuffers(p, std::span(&launch.node, 1));
    Lowerer lower(p, launch);
    if (root.op == "ce_labels_mean") {
        Block mean;
        auto result = zero;
        if (labels == rows && rows && classes) {
            const auto loss = ScalarExpr::symbol("k_loss", DType::F64);
            mean.push_back(ScalarBinding{"k_loss", zero});
            Block sum;
            const auto delta = lower.load(sum, root.inputs.at(0), row);
            sum.push_back(Assignment{"k_loss", subtract(loss, delta)});
            mean.push_back(Loop{"k_row", IndexExpr(0), IndexExpr(rows), 1, std::move(sum)});
            result = divide(loss, batchSize);
        }
        mean.push_back(Store{{launch.node, IndexExpr(0), Predicate(true)}, std::move(result)});
        kernel.statements.push_back(
            Conditional{Predicate::equal(firstLaneItem(launch), IndexExpr(0)), std::move(mean)});
        validateBody(kernel);
        return kernel;
    }

    kernel.faultSlot = p.nodes.size();
    if (labels != rows || !rows) {
        kernel.statements.push_back(
            Conditional{
                Predicate::equal(firstLaneItem(launch), IndexExpr(0)),
                {ReportFault{static_cast<uint32_t>(launch.node), {}}}});
        validateBody(kernel);
        return kernel;
    }

    const auto logits = root.inputs.at(0), labelInput = root.inputs.at(1);
    const auto column        = IndexExpr::variable("k_col");
    const auto selectedIndex = IndexExpr::variable("k_label_column");
    const auto rowOffset     = row * IndexExpr(classes);
    const auto expSum        = ScalarExpr::symbol("k_exp_sum", DType::F64);
    const auto rowMax        = ScalarExpr::symbol("k_row_max", DType::F64);
    const auto label         = ScalarExpr::symbol("k_label", DType::I64);
    const bool grad          = root.op == "ce_labels_grad";
    const auto loadLogit     = [&](Block &block, const IndexExpr &col) {
        return ScalarExpr::cast(DType::F64, lower.load(block, logits, rowOffset + col));
    };
    const auto expAt = [&](Block &block) {
        return ScalarExpr::apply(ScalarOp::Exp, {subtract(loadLogit(block, column), rowMax)});
    };
    Block inBounds;
    if (classes) {
        const auto first = loadLogit(inBounds, IndexExpr(0));
        inBounds.push_back(ScalarBinding{"k_row_max", first});
        Block maximum;
        const auto candidate = lower.bind(maximum, loadLogit(maximum, column));
        // std::max keeps its left operand unless the right one is strictly greater.
        maximum.push_back(
            Conditional{
                ScalarPredicate{ScalarCompare::Less, rowMax, candidate},
                {Assignment{"k_row_max", candidate}}});
        inBounds.push_back(Loop{"k_col", IndexExpr(1), IndexExpr(classes), 1, std::move(maximum)});
        inBounds.push_back(ScalarBinding{"k_exp_sum", zero});
        Block sum;
        const auto exp = expAt(sum);
        sum.push_back(Assignment{"k_exp_sum", ScalarExpr::apply(ScalarOp::Add, {expSum, exp})});
        inBounds.push_back(Loop{"k_col", IndexExpr(0), IndexExpr(classes), 1, std::move(sum)});
        if (grad) {
            const auto dy    = lower.load(inBounds, root.inputs.at(2), IndexExpr(0));
            const auto scale = lower.bind(inBounds, divide(dy, batchSize));
            Block columns;
            const auto prob = divide(expAt(columns), expSum);
            columns.push_back(ScalarBinding{"k_target", zero});
            columns.push_back(
                Conditional{
                    Predicate::equal(column, selectedIndex),
                    {Assignment{"k_target", one}}});
            const auto target = ScalarExpr::symbol("k_target", DType::F64);
            const auto value =
                ScalarExpr::apply(ScalarOp::Multiply, {scale, subtract(prob, target)});
            columns.push_back(
                Store{
                    {launch.node, rowOffset + column, Predicate(true)},
                    ScalarExpr::cast(DType::F32, value)});
            inBounds.push_back(
                Loop{"k_col", IndexExpr(0), IndexExpr(classes), 1, std::move(columns)});
        } else {
            const auto logSum   = ScalarExpr::apply(ScalarOp::Log, {expSum});
            const auto logZ     = ScalarExpr::apply(ScalarOp::Add, {rowMax, logSum});
            const auto selected = loadLogit(inBounds, selectedIndex);
            inBounds.push_back(
                Store{{launch.node, row, Predicate(true)}, subtract(selected, logZ)});
        }
    }
    Block otherwise{
        firstBadIndex(launch.node, labelInput, row, label, static_cast<int64_t>(classes))};
    if (!grad) {
        otherwise.push_back(Store{{launch.node, row, Predicate(true)}, zero});
    } else if (classes) {
        otherwise.push_back(
            Loop{
                "k_col",
                IndexExpr(0),
                IndexExpr(classes),
                1,
                {Store{
                    {launch.node, rowOffset + column, Predicate(true)},
                    ScalarExpr::literal(ScalarValue::f32(0))}}});
    }
    kernel.statements.push_back(
        Loop{
            "k_row",
            firstLaneItem(launch),
            IndexExpr(rows),
            size_t(launch.blockX) * launch.gridX,
            {Load{"k_label", {labelInput, row, Predicate(true)}, ScalarValue::i64(0)},
             CheckedIndex{
                 "k_label_column",
                 label,
                 static_cast<int64_t>(classes),
                 std::move(inBounds),
                 std::move(otherwise)}}});
    validateBody(kernel);
    return kernel;
}

KernelBody softmaxGradientBody(const Program &p, const Launch &launch) {
    const auto &root                   = p.nodes.at(launch.node);
    const auto [lanes, extent, stride] = softmaxGradientGeometry(p, root);
    auto kernel                        = kernelBuffers(p, launch.outputs);
    if (!lanes) {
        validateBody(kernel);
        return kernel;
    }

    Lowerer lower(p, launch);
    const auto lane  = IndexExpr::variable("k_lane");
    const auto axis  = IndexExpr::variable("k_axis");
    const auto inner = IndexExpr(stride);
    const auto at    = ((lane / inner) * IndexExpr(extent) + axis) * inner + lane % inner;
    const auto dot   = ScalarExpr::symbol("k_dot", DType::F64);
    const auto wide  = [&](Block &block, size_t input) {
        return ScalarExpr::cast(DType::F64, lower.load(block, root.inputs[input], at));
    };
    Block accumulate;
    const auto y = wide(accumulate, 0), dy = wide(accumulate, 1);
    const auto product = ScalarExpr::apply(ScalarOp::Multiply, {y, dy});
    // The host dot visits the axis in ascending order with a separate multiply and add.
    accumulate.push_back(Assignment{"k_dot", ScalarExpr::apply(ScalarOp::Add, {dot, product})});

    Block write;
    const auto output = wide(write, 0), upstream = wide(write, 1);
    const auto centered = ScalarExpr::apply(ScalarOp::Subtract, {upstream, dot});
    const auto result   = ScalarExpr::apply(ScalarOp::Multiply, {output, centered});
    write.push_back(
        Store{{launch.node, at, Predicate(true)}, ScalarExpr::cast(DType::F32, result)});

    kernel.statements.push_back(
        Loop{
            "k_lane",
            firstLaneItem(launch),
            IndexExpr(lanes),
            size_t(launch.blockX) * launch.gridX,
            {ScalarBinding{"k_dot", ScalarExpr::literal(ScalarValue::f64(0))},
             Loop{"k_axis", IndexExpr(0), IndexExpr(extent), 1, std::move(accumulate)},
             Loop{"k_axis", IndexExpr(0), IndexExpr(extent), 1, std::move(write)}}});
    validateBody(kernel);
    return kernel;
}

namespace {
ScalarExpr f64(double value) { return ScalarExpr::literal(ScalarValue::f64(value)); }
ScalarExpr arithmetic(ScalarOp op, ScalarExpr a, ScalarExpr b) {
    return ScalarExpr::apply(op, {std::move(a), std::move(b)});
}

struct LayerNormRow {
    ScalarExpr mean;
    ScalarExpr inverseStddev;
};

LayerNormRow layerNormRow(
    Lowerer &lower, Block &body, const IndexExpr &base, size_t width, size_t input,
    size_t epsilon) {
    using enum ScalarOp;
    const auto col   = IndexExpr::variable("k_col");
    const auto at    = base + col;
    const auto bound = IndexExpr(width);
    const auto count = f64(static_cast<double>(width));

    const auto sum = ScalarExpr::symbol("k_sum", DType::F64);
    body.push_back(ScalarBinding{"k_sum", f64(0.0)});
    Block sumTerms;
    const auto x = ScalarExpr::cast(DType::F64, lower.load(sumTerms, input, at));
    sumTerms.push_back(Assignment{"k_sum", arithmetic(Add, sum, x)});
    body.push_back(Loop{"k_col", IndexExpr(0), bound, 1, std::move(sumTerms)});
    const auto mean = lower.bind(body, arithmetic(Divide, sum, count));

    const auto squared = ScalarExpr::symbol("k_squared", DType::F64);
    body.push_back(ScalarBinding{"k_squared", f64(0.0)});
    Block varianceTerms;
    const auto value    = ScalarExpr::cast(DType::F64, lower.load(varianceTerms, input, at));
    const auto centered = lower.bind(varianceTerms, arithmetic(Subtract, value, mean));
    varianceTerms.push_back(
        Assignment{
            "k_squared",
            arithmetic(Add, squared, arithmetic(Multiply, centered, centered))});
    body.push_back(Loop{"k_col", IndexExpr(0), bound, 1, std::move(varianceTerms)});
    const auto var = lower.bind(body, arithmetic(Divide, squared, count));
    const auto eps = lower.load(body, epsilon, IndexExpr(0));
    const auto sd  = ScalarExpr::apply(Sqrt, {arithmetic(Add, var, eps)});
    return {mean, lower.bind(body, arithmetic(Divide, f64(1.0), sd))};
}
} // namespace

KernelBody layerNormBody(const Program &p, const Launch &launch) {
    using enum ScalarOp;
    using enum LayerNormStage;
    const auto &root         = p.nodes.at(launch.node);
    const auto [rows, width] = layerNormGeometry(p, root);
    const auto stage         = *layerNormStage(root.op);
    const auto items         = launchWorkItems(p, launch);
    auto kernel              = kernelBuffers(p, launch.outputs);
    if (!items) {
        validateBody(kernel);
        return kernel;
    }

    Lowerer lower(p, launch);
    const auto lane   = IndexExpr::variable("k_lane");
    const auto col    = IndexExpr::variable("k_col");
    const auto row    = IndexExpr::variable("k_row");
    const auto stride = size_t(launch.blockX) * launch.gridX;
    const auto wide   = [&](Block &body, size_t operand, const IndexExpr &at) {
        return ScalarExpr::cast(DType::F64, lower.load(body, root.inputs.at(operand), at));
    };
    const auto write = [&](Block &block, const IndexExpr &at, ScalarExpr value) {
        block.push_back(
            Store{{launch.node, at, Predicate(true)}, ScalarExpr::cast(root.dtype, value)});
    };

    Block body;
    if (stage == GradBeta || stage == GradGamma) {
        const auto at  = row * IndexExpr(width) + lane;
        const auto acc = ScalarExpr::symbol("k_acc", DType::F64);
        body.push_back(ScalarBinding{"k_acc", f64(0.0)});
        Block terms;
        auto term = wide(terms, stage == GradBeta ? 0 : 1, at);
        if (stage == GradGamma) {
            const auto x    = wide(terms, 0, at);
            const auto mean = wide(terms, 2, row * IndexExpr(2));
            const auto inv  = wide(terms, 2, row * IndexExpr(2) + IndexExpr(1));
            // The host multiplies dy by centered x before applying the inverse standard deviation.
            term = arithmetic(
                Multiply,
                arithmetic(Multiply, term, arithmetic(Subtract, x, mean)),
                inv);
        }
        terms.push_back(Assignment{"k_acc", arithmetic(Add, acc, term)});
        body.push_back(Loop{"k_row", IndexExpr(0), IndexExpr(rows), 1, std::move(terms)});
        write(body, lane, acc);
    } else {
        const auto base = lane * IndexExpr(width);
        const auto at   = base + col;
        auto [mean, inv] =
            layerNormRow(lower, body, base, width, root.inputs[0], root.inputs.back());
        if (stage == Stats) {
            write(body, lane * IndexExpr(2), mean);
            write(body, lane * IndexExpr(2) + IndexExpr(1), inv);
        } else if (stage == Forward) {
            // Forward stores its two statistics at element width before widening for the affine
            // map.
            mean =
                lower.bind(body, ScalarExpr::cast(DType::F64, ScalarExpr::cast(DType::F32, mean)));
            inv = lower.bind(body, ScalarExpr::cast(DType::F64, ScalarExpr::cast(DType::F32, inv)));
            Block affine;
            const auto x     = wide(affine, 0, at);
            const auto gamma = wide(affine, 1, col);
            const auto beta  = wide(affine, 2, col);
            const auto norm  = arithmetic(Multiply, arithmetic(Subtract, x, mean), inv);
            write(affine, at, arithmetic(Add, arithmetic(Multiply, norm, gamma), beta));
            body.push_back(Loop{"k_col", IndexExpr(0), IndexExpr(width), 1, std::move(affine)});
        } else {
            const auto hOf = [&](Block &block) {
                const auto dy    = wide(block, 2, at);
                const auto gamma = wide(block, 1, col);
                return lower.bind(block, arithmetic(Multiply, dy, gamma));
            };
            const auto sumH  = ScalarExpr::symbol("k_sum_h", DType::F64);
            const auto sumHX = ScalarExpr::symbol("k_sum_hx", DType::F64);
            body.push_back(ScalarBinding{"k_sum_h", f64(0.0)});
            body.push_back(ScalarBinding{"k_sum_hx", f64(0.0)});
            Block terms;
            const auto h = hOf(terms);
            const auto x = wide(terms, 0, at);
            const auto hx =
                arithmetic(Multiply, arithmetic(Multiply, h, arithmetic(Subtract, x, mean)), inv);
            terms.push_back(Assignment{"k_sum_h", arithmetic(Add, sumH, h)});
            terms.push_back(Assignment{"k_sum_hx", arithmetic(Add, sumHX, hx)});
            body.push_back(Loop{"k_col", IndexExpr(0), IndexExpr(width), 1, std::move(terms)});
            const auto count  = f64(static_cast<double>(width));
            const auto meanH  = lower.bind(body, arithmetic(Divide, sumH, count));
            const auto meanHX = lower.bind(body, arithmetic(Divide, sumHX, count));

            Block gradient;
            const auto g         = hOf(gradient);
            const auto value     = wide(gradient, 0, at);
            const auto norm      = arithmetic(Multiply, arithmetic(Subtract, value, mean), inv);
            const auto projected = arithmetic(
                Subtract,
                arithmetic(Subtract, g, meanH),
                arithmetic(Multiply, norm, meanHX));
            write(gradient, at, arithmetic(Multiply, inv, projected));
            body.push_back(Loop{"k_col", IndexExpr(0), IndexExpr(width), 1, std::move(gradient)});
        }
    }
    kernel.statements.push_back(
        Loop{"k_lane", firstLaneItem(launch), IndexExpr(items), stride, std::move(body)});
    validateBody(kernel);
    return kernel;
}

KernelBody adamRatesBody(const Program &p, const Launch &launch, bool certified) {
    const auto &root = p.nodes.at(launch.node);
    auto kernel      = kernelBuffers(p, launch.outputs);
    Lowerer lower(p, launch);
    const IndexExpr at(0);
    const auto step = lower.bind(
        kernel.statements,
        ScalarExpr::incrementI64(lower.load(kernel.statements, root.inputs.at(0), at)));
    for (size_t i = 0; i != 2; ++i) {
        auto value = lower.load(kernel.statements, root.inputs.at(i + (certified ? 1 : 3)), at);
        if (certified)
            value = ScalarExpr::adamCorrection(std::move(value), step);
        kernel.statements.push_back(Store{{launch.outputs.at(i), at, Predicate(true)}, value});
    }
    kernel.statements.push_back(Store{{launch.outputs.at(2), at, Predicate(true)}, step});
    validateBody(kernel);
    return kernel;
}

KernelBody adamLeafBody(const Program &p, const Launch &launch) {
    const auto &root = p.nodes.at(launch.node);
    auto kernel      = kernelBuffers(p, launch.outputs);
    if (!launch.elements) {
        validateBody(kernel);
        return kernel;
    }

    Lowerer lower(p, launch);
    const auto scalar = [&](size_t input) {
        return lower.load(kernel.statements, root.inputs.at(input), IndexExpr(0));
    };
    const auto rate  = scalar(4);
    const auto beta1 = scalar(5), beta2 = scalar(6);
    const auto epsilon  = scalar(7);
    const auto correct1 = scalar(8), correct2 = scalar(9);
    const auto one    = ScalarExpr::literal(ScalarValue::f64(1.0));
    const auto binary = [](ScalarOp op, ScalarExpr lhs, ScalarExpr rhs) {
        return ScalarExpr::apply(op, {std::move(lhs), std::move(rhs)});
    };
    using enum ScalarOp;
    const auto decay1 = lower.bind(kernel.statements, binary(Subtract, one, beta1));
    const auto decay2 = lower.bind(kernel.statements, binary(Subtract, one, beta2));

    const auto index = IndexExpr::variable("k_element");
    Block update;
    const auto element = [&](size_t input) {
        return lower.bind(
            update,
            ScalarExpr::cast(DType::F64, lower.load(update, root.inputs.at(input), index)));
    };
    const auto param = element(0), grad = element(1);
    const auto moment1 = element(2), moment2 = element(3);
    // Match tensor::kernels::adaptiveUpdateOne. Its second-moment product is
    // left-associated, and bias correction uses the new moments before f32 storage.
    const auto nextM = lower.bind(
        update,
        binary(Add, binary(Multiply, beta1, moment1), binary(Multiply, decay1, grad)));
    const auto nextV = lower.bind(
        update,
        binary(
            Add,
            binary(Multiply, beta2, moment2),
            binary(Multiply, binary(Multiply, decay2, grad), grad)));
    const auto numerator    = binary(Multiply, rate, binary(Divide, nextM, correct1));
    const auto rootV        = ScalarExpr::apply(Sqrt, {binary(Divide, nextV, correct2)});
    const auto denominator  = binary(Add, rootV, epsilon);
    const auto nextP        = binary(Subtract, param, binary(Divide, numerator, denominator));
    const std::array values = {nextP, nextM, nextV};
    for (size_t i = 0; i < values.size(); ++i)
        update.push_back(
            Store{
                {launch.outputs.at(i), index, Predicate(true)},
                ScalarExpr::cast(DType::F32, values[i])});
    kernel.statements.push_back(
        Loop{
            "k_element",
            firstLaneItem(launch),
            IndexExpr(launch.elements),
            size_t(launch.blockX) * launch.gridX,
            std::move(update)});
    validateBody(kernel);
    return kernel;
}
} // namespace camel::tiles::kernel
