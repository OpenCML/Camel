// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The revision the builder's footprint cache gives a body: two bodies that call each other are
 * read through `g` first, then `f` grows an effect and `g`'s footprint is read again. The cache
 * key is the whole reachable closure of both, so `g`'s key moves with `f`'s body and the second
 * read is a miss; a key that remembered only the first reading of `g` would answer the stale
 * footprint again and print `changed=0`.
 */

#include "camel/passes/test/resource_closure_revision.h"

#include "camel/compile/gir/resource_closure_revision.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/resources.h"

#include <array>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <utility>

namespace {

namespace rt  = camel::runtime;
namespace gir = camel::compile::gir;

using camel::core::type::FunctionType;
using camel::core::type::FunctionTypeFactory;
using camel::core::type::Type;

FunctionType *unaryInt() {
    FunctionTypeFactory factory;
    factory.addNormArg("x", Type::Int64(), false);
    factory.setExitType(Type::Int64());
    return factory.build();
}

void finish(rt::GraphTransaction &transaction, rt::gc_node_ref_t value) {
    auto &draft = transaction.edit();
    draft.setReturnNode(value, rt::GCReturnKind::Self);
    draft.setOutputNode(value);
    draft.setExitNode(value);
}

rt::gc_node_ref_t addPort(rt::GraphTransaction &transaction) {
    auto &draft                  = transaction.edit();
    const rt::gc_slot_idx_t slot = draft.allocateRuntimeSlot(Type::Int64());
    const rt::gc_node_ref_t port = draft.addPortNode(Type::Int64(), slot);
    draft.appendNormPort(port);
    return port;
}

} // namespace

const Function *ResourceClosureRevisionTestPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    const uint32_t firstId =
        static_cast<uint32_t>(program != nullptr ? program->tableSize() : 0) + 1000;
    const rt::GraphId idF = static_cast<rt::GraphId>(firstId);
    const rt::GraphId idG = static_cast<rt::GraphId>(firstId + 1);

    auto transactionF = rt::GraphTransaction::open(idF, unaryInt());
    auto transactionG = rt::GraphTransaction::open(idG, unaryInt());
    rt::GraphDraft *fGraph = &transactionF->edit();
    rt::GraphDraft *gGraph = &transactionG->edit();

    const rt::gc_node_ref_t portF = addPort(*transactionF);
    const rt::gc_node_ref_t portG = addPort(*transactionG);
    const rt::gc_node_ref_t callG = transactionF->edit().addFuncNode(idG, Type::Int64());
    const rt::gc_node_ref_t callF = transactionG->edit().addFuncNode(idF, Type::Int64());
    transactionF->edit().setNormInputs(callG, std::array<rt::gc_node_ref_t, 1>{portF});
    transactionG->edit().setNormInputs(callF, std::array<rt::gc_node_ref_t, 1>{portG});
    finish(*transactionF, callG);
    finish(*transactionG, callF);

    gir::ClosureDependencies dependencies = [&](const camel::graph::Graph &graph,
                                                const std::function<void(const camel::graph::Graph &)> &add) {
        const rt::GraphId id = rt::graphIdentity(graph);
        if (id == idF) {
            add(*gGraph);
        } else if (id == idG) {
            add(*fGraph);
        }
    };
    std::map<std::pair<std::uint32_t, std::uint64_t>, rt::GraphFootprint> cache;
    rt::ResourceOwner owner;
    owner.callee = [&](const camel::graph::Graph &graph,
                       rt::gc_node_ref_t) -> const camel::graph::Graph * {
        const rt::GraphId id = rt::graphIdentity(graph);
        if (id == idF) {
            return gGraph;
        }
        if (id == idG) {
            return fGraph;
        }
        return nullptr;
    };
    owner.closureRevision = [&](const camel::graph::Graph &graph) {
        return gir::closureRevisionOf(graph, dependencies, 0);
    };
    owner.cachedFootprint =
        [&](const camel::graph::Graph &graph) -> std::optional<rt::GraphFootprint> {
        const auto key = std::make_pair(
            static_cast<std::uint32_t>(rt::graphIdentity(graph)),
            gir::closureRevisionOf(graph, dependencies, 0));
        const auto found = cache.find(key);
        return found == cache.end() ? std::nullopt : std::optional<rt::GraphFootprint>(found->second);
    };
    owner.cacheFootprint = [&](const camel::graph::Graph &graph, rt::GraphFootprint footprint) {
        const auto key = std::make_pair(
            static_cast<std::uint32_t>(rt::graphIdentity(graph)),
            gir::closureRevisionOf(graph, dependencies, 0));
        cache.insert_or_assign(key, std::move(footprint));
    };

    const rt::GraphFootprint before = rt::footprintOf(owner, *gGraph);

    // `f` grows an effect after its call to `g`: a body it did not have when `g` was first read.
    const rt::gc_node_ref_t effect = transactionF->edit().addOperNode(
        camel::core::type::Type::Void(),
        nullptr,
        camel::core::uri::Println);
    transactionF->edit().setNormInputs(effect, std::array<rt::gc_node_ref_t, 1>{callG});
    transactionF->edit().setNodeRegion(effect, 0);

    const rt::GraphFootprint after = rt::footprintOf(owner, *gGraph);
    os << std::format(
        "[RESOURCE_CLOSURE] before={} after={} changed={}\n",
        rt::toString(before),
        rt::toString(after),
        rt::toString(before) != rt::toString(after) ? 1 : 0);
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(
    resourceClosureRevisionKernel,
    kResourceClosureRevisionTestPass,
    camel::execute::makePass<ResourceClosureRevisionTestPass>());
