// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Gives the `std::io/println` node of the entry graph one input past the 65535 a node record
 * addresses, and lets the commit raise.
 *
 * The case is built from the program rather than written as a call of 65536 arguments: the node
 * already exists with its source origin, 65536 copies of its own input make it over the format
 * limit, and the commit reaches the encoder before any validation could hide the reading. The
 * driver must report RuntimeDiag::NodeInputLimitExceeded at the `println` call.
 */

#include "camel/passes/test/node_input_limit.h"

#include "camel/core/operator_table.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_limits.h"
#include "camel/runtime/program.h"

#include <cstddef>
#include <ostream>
#include <span>
#include <string_view>
#include <vector>

const Function *NodeInputLimitTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        os << "NODE_INPUT_LIMIT MISSING: the pass was handed no program.\n";
        return passResultFunction(program);
    }

    // The node the case overgrows: `println` has a real source origin and at least one input. A
    // function body is a graph of its own; the program's root is the entry graph that calls it, so
    // the pass looks through the program's graphs. It prefers `main` and falls back to the first
    // graph holding the call, so an encoding that names the entry differently still finds it.
    GCGraph *target     = nullptr;
    gc_node_ref_t node   = kInvalidNodeRef;
    gc_node_ref_t source = kInvalidNodeRef;
    const auto findIn   = [&](GCGraph *graph) {
        if (graph == nullptr) {
            return false;
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const GCNode *record = *it;
            if (record == nullptr || record->kind != GCNodeKind::Oper) {
                continue;
            }
            const GCOperBody *body = graph->nodeBodyAs<GCOperBody>(it.ref());
            if (body == nullptr || body->uri() != camel::core::uri::Println) {
                continue;
            }
            const std::span<const gc_node_ref_t> inputs = graph->normInputsOf(it.ref());
            if (inputs.empty()) {
                continue;
            }
            target = graph;
            node   = it.ref();
            source = inputs.front();
            return true;
        }
        return false;
    };
    for (GCGraph *graph : program->graphs()) {
        if (graph != nullptr && graph->name() == "main" && findIn(graph)) {
            break;
        }
    }
    if (target == nullptr) {
        for (GCGraph *graph : program->graphs()) {
            if (findIn(graph)) {
                break;
            }
        }
    }
    if (target == nullptr || node == kInvalidNodeRef) {
        os << "NODE_INPUT_LIMIT MISSING: the program has no println node to overgrow.\n";
        return passResultFunction(program);
    }

    constexpr std::size_t kInputs = static_cast<std::size_t>(kMaxNodeInputs) + 1;
    RuntimeGraphDraftSession session(context_, program);
    GraphDraft &draft = session.edit(target).edit();
    const std::vector<gc_node_ref_t> inputs(kInputs, source);
    draft.setNormInputs(node, std::span<const gc_node_ref_t>(inputs));
    os << "NODE_INPUT_LIMIT graph=" << target->name() << " node=" << node
       << " inputs=" << inputs.size() << " origin=" << draft.nodeOrigin(node) << "\n";
    // The limit is checked by the encoder the commit runs; the exception leaves this pass so the
    // runner reports the diagnostic at the node's origin.
    (void)session.commit();
    os << "NODE_INPUT_LIMIT UNEXPECTED: the commit accepted the over-limit node.\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace

CAMEL_PASS_KERNEL(
    nodeInputLimitKernel,
    kNodeInputLimitTestPass,
    camel::execute::makePass<NodeInputLimitTestPass>());