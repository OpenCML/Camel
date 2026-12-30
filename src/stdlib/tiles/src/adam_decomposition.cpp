// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Expose the numerical stages of a device-scoped Adam call before region formation.

#include "tiles/internal/adam_decomposition.h"

#include "camel/core/context/context.h"
#include "camel/core/derivative.h"
#include "camel/core/mm/gen.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/executor.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph_edit.h"
#include "src/stdlib/nn/state.h"
#include "tiles/device.h"
#include "tiles/internal/graph_values.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/placement.h"

#include <array>
#include <stdexcept>
#include <string>
#include <vector>

namespace camel::tiles {
namespace {
using core::type::TupleType;
using core::type::Type;
using Node                   = runtime::gc_node_ref_t;
constexpr char kAdamState[]  = "nn:adam_state";
constexpr char kAdam[]       = "nn:adam";
constexpr char kAdamUnpack[] = "nn:adam_unpack";
constexpr char kAdamPack[]   = "nn:adam_pack";

// The state handle and the authoritative step stay on the host. Moment and clock arrays
// can follow the same residency rules as other ordinary arrays.
void splitAdam(
    core::context::Context &context, runtime::GraphTransaction &txn, Node original, bool init) {
    auto &draft         = txn.edit();
    const auto operands = draft.normInputsOf(original);
    const std::vector<Node> args(operands.begin(), operands.end());
    auto *model       = draft.header(args.front())->dataType;
    auto *gradient    = core::gradientTypeOf(model);
    auto *moments     = TupleType::create({gradient, gradient});
    auto *resultType  = draft.header(original)->dataType;
    const auto origin = draft.nodeOrigin(original);
    const auto attrs  = draft.nodeAttrs(original);
    const auto host   = core::attr::unite(
        attrs,
        core::attr::single(core::attr::key("on"), placeFactValue("std.host", 0)));
    const auto hostClock = core::attr::unite(
        host,
        core::attr::single(core::attr::key(nn::kAdamStateClockAttr), core::attr::unit()));
    const auto start = draft.nodeSlotCount();
    draft.setInsertRegion(draft.nodeRegion(original));
    const auto op = [&](const char *uri, Type *type, std::span<const Node> inputs, bool metadata) {
        const auto implementation = context.execMgr().findWithoutImport(uri);
        if (!implementation)
            throw std::logic_error(std::string("missing optimizer implementation: ") + uri);
        const auto id =
            draft.addOperNode(type, *implementation, uri, draft.allocateRuntimeSlot(type));
        draft.setNormInputs(id, inputs);
        draft.setNodeAttrs(id, metadata ? host : attrs);
        return id;
    };
    const auto field = [&](Node aggregate, uint32_t index) {
        auto *type    = static_cast<TupleType *>(draft.header(aggregate)->dataType)->typeAt(index);
        const auto id = draft.addMemberReadNode(type, index, draft.allocateRuntimeSlot(type));
        draft.setNormInputs(id, std::span(&aggregate, 1));
        return id;
    };

    Node first, replacement;
    if (init) {
        first = op("nn:adam_zero_trees", moments, args, false);
        const auto zero =
            draft.materializeStaticValue(core::rtdata::toSlot(int64_t{0}), Type::Int64());
        replacement = op(kAdamPack, resultType, std::array{first, zero}, true);
    } else {
        auto *stateType = static_cast<TupleType *>(resultType)->typeAt(1);
        auto *rates     = TupleType::create(core::type::type_vec_t(6, Type::Float64()));
        auto *clockType = core::type::ArrayType::create(Type::Int64(), nn::kAdamClockShape);
        auto *unpacked =
            TupleType::create({moments, rates, Type::Int64(), clockType, Type::Int64()});
        std::vector<Node> stateArgs{args[0]};
        stateArgs.insert(stateArgs.end(), args.begin() + 2, args.end());
        first = op(kAdamUnpack, unpacked, stateArgs, true);
        draft.setNodeAttrs(first, hostClock);
        const auto oldMoments = field(first, 0);
        const auto hostRates  = field(first, 1);
        const auto step       = field(first, 2);
        const auto clock      = field(first, 3);
        const auto guard      = field(first, 4);
        const auto rate       = field(hostRates, 0);
        const auto beta1      = field(hostRates, 1);
        const auto beta2      = field(hostRates, 2);
        const auto epsilon    = field(hostRates, 3);
        const auto corrected =
            op("nn:adam_rates_step",
               TupleType::create({Type::Float64(), Type::Float64(), clockType}),
               std::array{clock, beta1, beta2, field(hostRates, 4), field(hostRates, 5), guard},
               false);
        draft.setNodeAttrs(
            corrected,
            core::attr::unite(
                attrs,
                core::attr::single(core::attr::key(kAdamRatesGuardAttr), core::attr::unit())));
        // Keep the correction projections as direct device dependencies. Packing a
        // rates tuple here would otherwise introduce a host construction between stages.
        const auto update =
            op("nn:adam_update_trees",
               TupleType::create({model, gradient, gradient}),
               std::array{
                   args[0],
                   args[1],
                   oldMoments,
                   rate,
                   beta1,
                   beta2,
                   epsilon,
                   field(corrected, 0),
                   field(corrected, 1)},
               false);
        const auto nextModel = field(update, 0);
        const auto nextMoments =
            packGraphAggregate(draft, moments, std::array{field(update, 1), field(update, 2)});
        const auto state =
            op(kAdamPack, stateType, std::array{nextMoments, step, field(corrected, 2)}, true);
        draft.setNodeAttrs(state, hostClock);
        replacement = packGraphAggregate(draft, resultType, std::array{nextModel, state});
    }
    for (Node node = start; node < draft.nodeSlotCount(); ++node)
        draft.setNodeOrigin(node, origin);
    // The result retains the original statement place. Its first operation must
    // follow the same predecessors so input validation cannot fault ahead of them.
    using camel::graph::EdgeKind;
    for (auto kind : {EdgeKind::Sync, EdgeKind::Order})
        for (auto predecessor : draft.view().predecessors(original, kind))
            (void)draft.appendOrderDependency(first, predecessor);
    draft.takeStatementPlace(original, replacement);
    draft.replaceCompletionRefs(original, replacement);
    runtime::replaceValueUsesOnto(txn, original, replacement);
    draft.eraseNode(original);
    draft.setInsertRegion(0);
}
} // namespace

AdamOperator classifyAdamOperator(core::OperId oper) {
    const auto &operators = core::OperatorTable::instance();
    if (oper == operators.lookup(kAdamState))
        return AdamOperator::Initialize;
    if (oper == operators.lookup(kAdam))
        return AdamOperator::Update;
    if (oper == operators.lookup(kAdamUnpack) || oper == operators.lookup(kAdamPack))
        return AdamOperator::HostMetadata;
    return AdamOperator::Other;
}

bool canDecomposeAdam(
    const runtime::GCGraph &graph, runtime::gc_node_ref_t node, const GpuScopes &scopes,
    AdamOperator operation) {
    const bool init = operation == AdamOperator::Initialize;
    if ((!init && operation != AdamOperator::Update) || !scopes.covers(graph, node))
        return false;
    const auto args = graph.normInputsOf(node);
    if ((init && args.size() != 1) || (!init && (args.size() < 4 || args.size() > 7)) ||
        !supportsAdamParameter(graph.node(args.front())->dataType()))
        return false;
    if (init)
        return true;
    if (!supportsAdamParameter(graph.node(args[1])->dataType()))
        return false;
    for (size_t i = 3; i < args.size(); ++i) {
        const auto width = deviceScalarDType(graph.node(args[i])->dataType());
        if (width != DType::F32 && width != DType::F64)
            return false;
    }
    return true;
}

const runtime::Program *
decomposeAdam(core::context::Context &context, const runtime::Program *program) {
    const auto &operators = core::OperatorTable::instance();
    if (!operators.lookup(kAdamState) && !operators.lookup(kAdam))
        return program;
    const GpuScopes scopes(runtime::frozenResourceOwner(*program));
    core::mm::NoCollectionScope noCollection;
    runtime::RuntimeGraphDraftSession session(context.shared_from_this(), program);
    bool changed = false;
    for (auto *graph : session.collectReachableRuntimeGraphs()) {
        for (runtime::gc_node_ref_t node = 0; node < graph->nodeCount(); ++node) {
            if (graph->node(node)->kind != runtime::GCNodeKind::Oper)
                continue;
            const auto id        = graph->nodeBodyAs<runtime::GCOperBody>(node)->oper;
            const auto operation = classifyAdamOperator(id);
            if (canDecomposeAdam(*graph, node, scopes, operation)) {
                splitAdam(
                    context,
                    session.edit(graph),
                    node,
                    operation == AdamOperator::Initialize);
                changed = true;
            }
        }
    }
    return changed ? session.commit() : program;
}
} // namespace camel::tiles
