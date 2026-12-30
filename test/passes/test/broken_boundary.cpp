// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The two passes of broken_boundary.h: each writes one thing a pass may not do and returns the
 * program, so the check every pass ends with has something to refuse. What they print is what the
 * plan compares: the pass ran, and the graph it handed back is the one the guard names.
 */

#include "camel/passes/test/broken_boundary.h"

#include "camel/core/context/context_fwd.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/base.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/branch_draft.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph_txn.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/program.h"

#include <cstring>
#include <stdexcept>
#include <vector>

using namespace camel::runtime;

const Function *BreakExitTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *root    = program->root();
    if (root == nullptr) {
        os << "test::break_exit: no root graph\n";
        return passResultFunction(program);
    }
    const gc_node_ref_t exit = root->exitNodeRef();
    if (exit == kInvalidNodeRef) {
        os << "test::break_exit: the root graph has no exit node\n";
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction = session.edit(root);
    transaction.edit().eraseNode(exit);
    os << "test::break_exit: erased exit node " << static_cast<unsigned>(exit) << '\n';
    return passResultFunction(session.commit());
}

const Function *BreakPortsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *root    = program->root();
    if (root == nullptr) {
        os << "test::break_ports: no root graph\n";
        return passResultFunction(program);
    }
    // The first operator node of any graph the program has gets its first ordinary port pointed at a
    // node of no type: the port is live, so the graph encodes, and the call it stands for is one
    // nothing can run. The root graph of a whole program is a wrapper around the entry function,
    // so the operator is in the graph of the function itself.
    GCGraph *targetGraph = nullptr;
    gc_node_ref_t target = kInvalidNodeRef;
    for (auto *graph : program->graphs()) {
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const GCNode *record = graph->node(it.ref());
            if (record != nullptr && record->kind == GCNodeKind::Oper) {
                targetGraph = graph;
                target      = it.ref();
                break;
            }
        }
        if (target != kInvalidNodeRef) {
            break;
        }
    }
    if (target == kInvalidNodeRef) {
        os << "test::break_ports: the program has no operator node\n";
        return passResultFunction(program);
    }
    const std::span<const gc_node_ref_t> given = targetGraph->normInputsOf(target);
    std::vector<gc_node_ref_t> ports(given.begin(), given.end());
    if (ports.empty()) {
        os << "test::break_ports: operator node " << static_cast<unsigned>(target) << " has no ports\n";
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction = session.edit(targetGraph);
    auto &draft       = transaction.edit();
    const gc_node_ref_t untyped = draft.addDataNode(nullptr, 0);
    ports[0]                    = untyped;
    draft.setNormInputs(target, ports);
    os << "test::break_ports: operator node " << static_cast<unsigned>(target)
       << " port 0 now reads untyped node " << static_cast<unsigned>(untyped) << '\n';
    return passResultFunction(session.commit());
}

const Function *DanglePortTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    GCGraph *targetGraph = nullptr;
    gc_node_ref_t target = kInvalidNodeRef;
    for (auto *graph : program->graphs()) {
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const GCNode *record = graph->node(it.ref());
            if (record != nullptr && record->kind == GCNodeKind::Oper) {
                targetGraph = graph;
                target      = it.ref();
                break;
            }
        }
        if (target != kInvalidNodeRef) {
            break;
        }
    }
    if (target == kInvalidNodeRef) {
        os << "test::dangle_port: the program has no operator node\n";
        return passResultFunction(program);
    }
    const std::span<const gc_node_ref_t> given = targetGraph->normInputsOf(target);
    std::vector<gc_node_ref_t> ports(given.begin(), given.end());
    if (ports.empty()) {
        os << "test::dangle_port: operator node " << static_cast<unsigned>(target) << " has no ports\n";
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction = session.edit(targetGraph);
    ports[0]          = kInvalidNodeRef;
    transaction.edit().setNormInputs(target, ports);
    os << "test::dangle_port: operator node " << static_cast<unsigned>(target)
       << " port 0 now reads a node the graph does not have\n";
    return passResultFunction(session.commit());
}

const Function *FailsWithValueTestPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    os << "test::fails_with_value: ending with an error value instead of a program\n";
    failWithErrorValue(camel::core::rtdata::makeError(
        "TestFailure", "this test pass ended with an error value", "<test::fails_with_value>"));
    return nullptr;
}

const Function *BreakJoinTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program->root() == nullptr) {
        os << "test::break_join: no root graph\n";
        return passResultFunction(program);
    }
    for (auto *graph : program->graphs()) {
        // A branch that names one arm more than it reads values for: the draft is allowed to be
        // inconsistent, and the encoder is the place that refuses it.
        gc_node_ref_t pick = kInvalidNodeRef;
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            if ((*it)->kind != GCNodeKind::Pick || pick != kInvalidNodeRef) {
                continue;
            }
            pick = it.ref();
        }
        if (pick == kInvalidNodeRef) {
            continue;
        }
        RuntimeGraphDraftSession session(context_, program);
        auto &transaction = session.edit(graph);
        auto &draft       = transaction.edit();
        GCPickBody body;
        std::memcpy(&body, draft.payloadOf(pick).data(), sizeof(body));
        ++body.armCount;
        DraftNodeInit init = branch_draft_detail::snapshotOf(draft, pick);
        init.payload       = std::span<const std::byte>(
            reinterpret_cast<const std::byte *>(&body),
            sizeof(body));
        draft.rewriteNode(pick, init);
        os << "test::break_join: branch " << static_cast<unsigned>(pick) << " now names "
           << body.armCount << " arms\n";
        return passResultFunction(session.commit());
    }
    os << "test::break_join: the program has no branch node\n";
    return passResultFunction(program);
}

const Function *NestedBreakTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // The nested pass is named the way `std::cxx::saturate` names `opt::saturate` and the
    // `std::opt` rounds name `rules::simplify`: through the registry, not through a hand-built
    // object. The spec is the source spelling a pipeline writes (`test::break_exit`); the kernel is
    // registered under the operator URI (`test:break_exit`), and `passDisplayName` is the one rule
    // between them.
    const PassRunResult nested =
        applyRegisteredPass(program, passDisplayName(kBreakExitTestPass), context_, os, this);
    os << "test::nested_break: the nested pass returned "
       << (nested.program == nullptr ? "nothing" : "a program") << '\n';
    return passResultFunction(nested.program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(failsWithValueKernel, kFailsWithValueTestPass, camel::execute::makePass<FailsWithValueTestPass>());
CAMEL_PASS_KERNEL(breakJoinKernel, kBreakJoinTestPass, camel::execute::makePass<BreakJoinTestPass>());
CAMEL_PASS_KERNEL(breakExitKernel, kBreakExitTestPass, camel::execute::makePass<BreakExitTestPass>());
CAMEL_PASS_KERNEL(breakPortsKernel, kBreakPortsTestPass, camel::execute::makePass<BreakPortsTestPass>());
CAMEL_PASS_KERNEL(danglePortKernel, kDanglePortTestPass, camel::execute::makePass<DanglePortTestPass>());
CAMEL_PASS_KERNEL(nestedBreakKernel, kNestedBreakTestPass, camel::execute::makePass<NestedBreakTestPass>());

namespace {

using camel::execute::PassKernel;

/// A pass that refuses to be built. The throw is the point: it is what the construction receiver
/// exists to turn into a named diagnostic instead of a terminate.

} // namespace
CAMEL_PASS_KERNEL(
    brokenMakerKernel,
    kBrokenMakerTestPass,
    [](const camel::core::context::context_ptr_t &,
       const PassArgs &) -> std::unique_ptr<GraphIRPass> {
        throw std::runtime_error("this test pass refuses to be built, and says so");});

