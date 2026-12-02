/**
 * Copyright (c) 2024 the OpenCML Organization
 * Camel is licensed under the MIT license: https://opensource.org/license/mit
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND.
 * Author: Camel Contributors
 * Created: Oct. 18, 2026
 * Updated: Dec. 03, 2026
 * Supported by: National Key Research and Development Program of China
 */

// Check physical lowering against the core map, including quotient/remainder views.
#include "tiles/internal/access.h"
#include "tiles/internal/serial_execute.h"
#include "tiles/program.h"
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace camel::tiles;
namespace sem = camel::core::sem;
namespace {
sem::IndexedInstance domain(const Shape &shape) {
    sem::IndexedInstance result;
    for (size_t i = 0; i < shape.size(); ++i) {
        result.domain.dims.push_back({"d" + std::to_string(i), result.exprs.constant(shape[i]), sem::DimRole::Parallel});
        result.output.coords.push_back(result.exprs.dim(static_cast<uint32_t>(i)));
    }
    return result;
}
Program view(Shape source, Shape target, sem::IndexedInstance instance) {
    Program p;
    p.nodes = {{.op = "input", .shape = std::move(source)},
               {.op = "reindex", .shape = std::move(target), .inputs = {0}, .indexing = std::move(instance)}};
    return p;
}
template<class F> void rejects(const Program &source, F change, const std::string &reason) {
    auto p = source;
    change(p.nodes[1], *p.nodes[1].indexing);
    try { (void)kernel::coreViewAddress(p, p.nodes[1], kernel::IndexExpr(0)); }
    catch (const std::exception &error) {
        if (std::string(error.what()).find(reason) != std::string::npos) return;
        throw;
    }
    throw std::runtime_error("accepted malformed core view: " + reason);
}

void checkIntegerView() {
    const std::array<int64_t, 4> expected{
        INT64_MIN, INT64_MAX, 9007199254740993LL, -9007199254740993LL};
    Program p;
    p.nodes = {
        {.op = "input",
         .shape = {8},
         .integerData = {0, expected[0], 0, expected[1], 0, expected[2], 0, expected[3]},
         .dtype = DType::I64},
        {.op = "reindex",
         .shape = {4},
         .inputs = {0},
         .offset = 1,
         .strides = {2},
         .dtype = DType::I64},
        {.op = "reshape", .shape = {2, 2}, .inputs = {1}, .dtype = DType::I64}};
    p.outputs = {2};
    for (const bool fuse : {false, true}) {
        generate(p, {.fuseElementwise = fuse});
        if (p.launches.size() != (fuse ? size_t(1) : size_t(2)) ||
            p.source().find("reinterpret_cast<long long*>") == std::string::npos)
            throw std::runtime_error("i64 view lost its typed loads and stores in CUDA source");
        std::vector<kernel::SerialBuffer> buffers;
        for (const auto &node : p.nodes)
            buffers.push_back(
                {node.dtype, hostData(node) ? hostStorage(node) : std::vector<std::byte>(bytes(node))});
        for (auto launch : p.launches) {
            const auto body = kernel::serialBody(p, launch);
            auto run = kernel::serialExecute(
                body, {launch.blockX, launch.blockY, launch.gridX, launch.gridY}, std::move(buffers));
            buffers = std::move(run.buffers);
        }
        std::array<int64_t, 4> actual{};
        std::memcpy(actual.data(), buffers.back().bytes.data(), actual.size() * sizeof(int64_t));
        if (actual != expected)
            throw std::runtime_error("i64 view changed the integer's stored bits");
    }

    auto &result = p.nodes.back();
    result.op = "neg";
    result.shape = p.nodes[1].shape;
    try {
        validate(p);
    } catch (const std::runtime_error &error) {
        if (std::string(error.what()).find("i64 positions or views") == std::string::npos)
            throw;
        std::cout << "tiles i64 views: fused and unfused copies preserve integer bits and refuse arithmetic\n";
        return;
    }
    throw std::runtime_error("accepted i64 arithmetic in a tensor launch");
}

void checkTakeFaultOrder() {
    constexpr int64_t firstFault = -9007199254740993LL;
    sem::OperatorSemantics contract;
    contract.faults = std::vector<sem::FaultSpec>{{sem::FaultKind::IndexOutOfRange, 1}};
    for (const int64_t width : {0, 1}) {
        auto instance = domain({4, width});
        instance.domain.params.push_back(
            {.name = "rows", .source = sem::ParamSource::Extent, .operand = 0, .axis = 0, .value = 2});
        instance.norm = {
            {.kind = sem::AccessKind::Indirect,
             .coords = {sem::kNoExpr, instance.output.coords[1]},
             .onInvalid = sem::OnInvalid::Fault,
             .indirect = sem::Indirect{.indexOperand = 1,
                                       .indexCoords = {instance.output.coords[0]},
                                       .axis = 0}},
            {.kind = sem::AccessKind::Affine, .coords = {instance.output.coords[0]}}};
        Program p;
        p.contracts = {{.declaration = &contract}};
        p.nodes = {
            {.op = "input",
             .shape = {2, width},
             .integerData = std::vector<int64_t>(static_cast<size_t>(2 * width)),
             .dtype = DType::I64},
            {.op = "input",
             .shape = {4},
             .integerData = {0, firstFault, INT64_MAX, 1},
             .dtype = DType::I64},
            {.op = "take",
             .shape = {4, width},
             .inputs = {0, 1},
             .dtype = DType::I64,
             .semantic = 0,
             .indexing = std::move(instance)}};
        Launch launch{
            .node = 2, .members = {2}, .elements = elements(p.nodes[2].shape), .blockX = 2};
        const auto body = kernel::takeBody(p, launch);
        std::vector<kernel::SerialBuffer> buffers{
            {DType::I64, hostStorage(p.nodes[0])},
            {DType::I64, hostStorage(p.nodes[1])},
            {DType::I64, std::vector<std::byte>(bytes(p.nodes[2]))}};
        // The serial grid runs lane 0's rows 0 and 2 before lane 1 sees row 1.
        const auto run = kernel::serialExecute(body, {2, 1, 1, 1}, std::move(buffers));
        if (!run.faulted || run.fault != launch.node || run.faultIndex != firstFault)
            throw std::runtime_error("take reports the first bad index in input order");
    }
    std::cout << "tiles take faults: the winning lane preserves the earliest i64 index even at zero width\n";
}
}
void checkCoreViews() {
    auto instance = domain({2, 4, 3});
    const auto flat = instance.exprs.add(instance.exprs.scale(3, instance.exprs.dim(0)), instance.exprs.dim(2));
    const auto two = instance.exprs.constant(2);
    instance.norm = {{.kind = sem::AccessKind::Affine,
                      .coords = {instance.exprs.floorDiv(flat, two), instance.exprs.mod(flat, two)}},
                     {.kind = sem::AccessKind::None}};
    auto p = view({3, 2}, {2, 4, 3}, instance);
    const auto address = kernel::coreViewAddress(p, p.nodes[1], kernel::IndexExpr::variable("i"));
    for (size_t i = 0; i < 24; ++i)
        if (address.evaluate({{"i", i}}) != (i / 12) * 3 + i % 3)
            throw std::runtime_error("quasi-affine core view changed its logical map");
    auto permutation = domain({4, 2, 3});
    permutation.norm = {{.kind = sem::AccessKind::Affine,
                         .coords = {permutation.exprs.dim(1), permutation.exprs.dim(2), permutation.exprs.dim(0)}}};
    const auto permuted = view({2, 3, 4}, {4, 2, 3}, permutation);
    const auto permAddress = kernel::coreViewAddress(permuted, permuted.nodes[1], kernel::IndexExpr::variable("i"));
    for (size_t i = 0; i < 24; ++i)
        if (permAddress.evaluate({{"i", i}}) != ((i / 3) % 2) * 12 + (i % 3) * 4 + i / 6)
            throw std::runtime_error("strided core view changed its logical map");
    auto emptyMap = domain({0, 4});
    emptyMap.norm = {{.kind = sem::AccessKind::Affine, .coords = {emptyMap.exprs.constant(-1)}}};
    const auto empty = view({0}, {0, 4}, emptyMap);
    if (kernel::coreViewAddress(empty, empty.nodes[1], kernel::IndexExpr(0)).evaluate({}) != 0)
        throw std::runtime_error("empty core view evaluated an unused address");
    rejects(p, [](auto &, auto &i) { i.norm[0].coords[0] = i.exprs.constant(3); }, "outside operand domain");
    rejects(p, [](auto &, auto &i) { i.norm[0].coords[0] = i.exprs.constant(-1); }, "negative or unresolved");
    rejects(p, [](auto &, auto &i) { i.norm[1].kind = sem::AccessKind::Affine; }, "unbound operand");
    rejects(p, [](auto &n, auto &) { n.strides = {6, 0, 1}; }, "private strides");
    rejects(p, [](auto &n, auto &) { n.shape = {2, 4, 2}; }, "does not match the output");
    rejects(p, [](auto &, auto &i) { i.output.coords[0] = i.exprs.dim(1); }, "identity domain");
    rejects(p, [](auto &, auto &i) {
        i.norm[0].coords[0] = i.exprs.add(i.exprs.constant(INT64_MAX), i.exprs.dim(0));
    }, "addition overflow");
    checkIntegerView();
    checkTakeFaultOrder();
    std::cout << "tiles core views: quasi-affine maps, strided simplification, empty domains and rejected mutations passed\n";
}
