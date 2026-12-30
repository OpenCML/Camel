// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY check of the reading the forward rewrite keeps of which values reach a tangent-typed
 * port (see reach_readback.h). The reading is kept on a draft, taken again when the number it was
 * taken at moves; the check reads it, rewires one edge without adding a node, and reads it again:
 * the node count did not move and keeps the old answer, the draft's mutation count moved and the
 * reading is taken again.
 */

#include "camel/passes/test/reach_readback.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"

#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

namespace rt = camel::runtime;

using camel::core::type::FunctionType;
using camel::core::type::FunctionTypeFactory;
using camel::core::type::Type;

FunctionType *unaryFloat() {
    FunctionTypeFactory factory;
    factory.addNormArg("x", Type::Float(), false);
    factory.setExitType(Type::Float());
    return factory.build();
}

/// Whether a value can carry a tangent. The forward rewrite asks `hasTangentType` of a port's
/// type and takes every float type; one float port stands for those here.
bool carriesTangent(Type *type) {
    return type == Type::Float() || type == Type::Float32() || type == Type::Float64();
}

/// Which values reach a tangent-typed port, the way `ForwardRewrite::dependsOnTangentPort`
/// computes it: the ports that carry a tangent, and every user of what they reach -- norm, with
/// and sync users alike.
std::unordered_set<rt::gc_node_ref_t> readReach(rt::GraphTransaction &transaction) {
    rt::GraphDraft &draft = transaction.edit();
    std::unordered_set<rt::gc_node_ref_t> reach;
    std::vector<rt::gc_node_ref_t> work;
    for (rt::gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        const rt::DraftNodeHeader *header = draft.header(id);
        if (header == nullptr || draft.view().kindOf(id) != camel::graph::NodeKind::Port ||
            !carriesTangent(header->dataType)) {
            continue;
        }
        reach.insert(id);
        work.push_back(id);
    }
    while (!work.empty()) {
        const rt::gc_node_ref_t value = work.back();
        work.pop_back();
        for (const std::span<const rt::gc_node_ref_t> users :
             {draft.normUsersOf(value), draft.withUsersOf(value), draft.syncUsersOf(value)}) {
            for (rt::gc_node_ref_t user : users) {
                if (reach.insert(user).second) {
                    work.push_back(user);
                }
            }
        }
    }
    return reach;
}

/// A reading kept on a draft the way the forward rewrite keeps it: the set and the number it was
/// taken at. `keyIsNodeCount` picks that number -- the node count for the key the rewrite used
/// before, the draft's mutation count for the one it uses now.
struct Reading {
    bool keyIsNodeCount = true;
    std::unordered_set<rt::gc_node_ref_t> reach;
    std::optional<uint64_t> stamp;

    bool dependsOnTangentPort(rt::GraphTransaction &transaction, rt::gc_node_ref_t node) {
        rt::GraphDraft &draft = transaction.edit();
        const uint64_t now =
            keyIsNodeCount ? static_cast<uint64_t>(draft.nodeSlotCount()) : draft.mutations();
        if (stamp != now) {
            reach = readReach(transaction);
            stamp = now;
        }
        return reach.contains(node);
    }
};

} // namespace

const Function *ReachReadbackTestPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    const uint32_t firstId =
        static_cast<uint32_t>(program != nullptr ? program->tableSize() : 0) + 1000;
    auto transaction = rt::GraphTransaction::open(static_cast<rt::GraphId>(firstId), unaryFloat());
    rt::GraphDraft &draft = transaction->edit();

    const rt::gc_slot_idx_t slot   = draft.allocateRuntimeSlot(Type::Float());
    const rt::gc_node_ref_t port   = draft.addPortNode(Type::Float(), slot);
    draft.appendNormPort(port);
    // A value that reads nothing: it reaches no tangent-typed port yet.
    const rt::gc_node_ref_t value =
        draft.addOperNode(Type::Void(), nullptr, camel::core::uri::Println);
    draft.setOutputNode(value);
    draft.setExitNode(value);
    draft.setReturnNode(value, rt::GCReturnKind::Self);

    Reading countKeyed{.keyIsNodeCount = true};
    Reading mutationsKeyed{.keyIsNodeCount = false};
    const bool beforeCount     = countKeyed.dependsOnTangentPort(*transaction, value);
    const bool beforeMutations = mutationsKeyed.dependsOnTangentPort(*transaction, value);
    const size_t nodesBefore   = draft.nodeSlotCount();
    const uint64_t mutationsBefore = draft.mutations();

    // Only an edge is changed: the value reads the port. No node is added or erased.
    draft.setNormInputs(value, std::array<rt::gc_node_ref_t, 1>{port});
    const size_t nodesAfter     = draft.nodeSlotCount();
    const uint64_t mutationsAfter = draft.mutations();

    const bool afterCount     = countKeyed.dependsOnTangentPort(*transaction, value);
    const bool afterMutations = mutationsKeyed.dependsOnTangentPort(*transaction, value);

    os << std::format(
        "REACH_READBACK before_count_key={} before_mutations_key={} edges_only={} "
        "mutations_moved={} count_key_after={} mutations_key_after={}\n",
        beforeCount ? 1 : 0,
        beforeMutations ? 1 : 0,
        nodesAfter == nodesBefore ? 1 : 0,
        mutationsAfter != mutationsBefore ? 1 : 0,
        afterCount ? 1 : 0,
        afterMutations ? 1 : 0);
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    reachReadbackKernel, kReachReadbackTestPass, camel::execute::makePass<ReachReadbackTestPass>());
