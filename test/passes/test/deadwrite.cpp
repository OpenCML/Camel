// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The judgement `camel::runtime::deadWrite` makes, printed for a plan to pin
 * (`camel/runtime/effect_liveness.h`). Every graph of the program is walked, in node index order,
 * and every node whose declaration says it writes a place of the program prints one line:
 *
 *   DEADWRITE graph=<name> node=<ref> oper=<uri> rooted=<0|1> read=<0|1> dead=<0|1>
 *
 * The program is passed on unchanged: this is an inspection, not a rewrite.
 */

#include "camel/passes/test/deadwrite.h"

#include "camel/core/operator_table.h"
#include "camel/execute/pass/registration.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/program.h"
#include "src/stdlib/std/cxx/opt/generic/rewrite.h"

const Function *DeadWriteTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    const auto &table = camel::core::OperatorTable::instance();
    for (const auto *graph : program->graphs()) {
        if (graph == nullptr) {
            continue;
        }
        for (uint32_t index = 0; index < graph->nodeCount(); ++index) {
            const gc_node_ref_t ref = static_cast<gc_node_ref_t>(index);
            const GCNode *node      = graph->node(ref);
            if (node == nullptr || node->kind != GCNodeKind::Oper) {
                continue;
            }
            const auto *body = graph->nodeBodyAs<GCOperBody>(ref);
            if (body == nullptr) {
                continue;
            }
            // A node that writes nothing is not what this pass reports: the judgement is about a
            // write, and printing every operation would bury the ones it is about. The record's
            // answer is the one asked here (`Effectful` reaches outside the program, `StateOnly`
            // is the program's own cells, and a clause nobody stated is read as the global
            // resource's write), which is the same pair of words the pass has always judged by.
            const auto effect = table.effectOf(body->oper);
            bool writes       = effect == camel::core::sem::Effect::Effectful ||
                          effect == camel::core::sem::Effect::Undeclared;
            const auto inputs = graph->normInputsOf(ref);
            for (size_t port = 0; port < inputs.size() && !writes; ++port) {
                writes = table.writesOperand(body->oper, false, port);
            }
            if (!writes) {
                continue;
            }
            os << "DEADWRITE graph=" << graph->name() << " node=" << ref << " oper=" << body->uri()
               << " rooted=" << (writeIsRooted(*graph, ref) ? 1 : 0)
               << " read=" << (valueIsRead(*graph, ref) ? 1 : 0)
               << " dead=" << (deadWrite(*graph, ref) ? 1 : 0) << "\n";
        }
    }
    // Every aggregate, and what the judgement says about its last member: a refusal that cannot say
    // which guard refused cannot be told from a guard written wrong.
    for (const auto *graph : program->graphs()) {
        for (uint32_t index = 0; index < graph->nodeCount(); ++index) {
            const gc_node_ref_t ref = static_cast<gc_node_ref_t>(index);
            if (camel::runtime::aggregateArity(*graph, ref) == 0) {
                continue;
            }
            os << "AGGREGATE graph=" << graph->name() << " node=" << ref
               << " arity=" << camel::runtime::aggregateArity(*graph, ref)
               << " inputs=" << graph->normInputsOf(ref).size() << " members=";
            for (gc_node_ref_t member : graph->normInputsOf(ref)) {
                const GCNode *memberNode = graph->node(member);
                os << member << ":"
                   << (memberNode == nullptr ? -1 : static_cast<int>(memberNode->kind)) << ",";
            }
            os << " verdict="
               << camel::runtime::aggregateTailVerdictName(
                      camel::runtime::aggregateTailVerdict(*graph, ref))
               << "\n";
        }
        // A closure, and every kind of user it still has: whether the sweep may take it is a
        // question about these counts, so the count that blocked it has to be readable.
        for (uint32_t index = 0; index < graph->nodeCount(); ++index) {
            const gc_node_ref_t ref = static_cast<gc_node_ref_t>(index);
            if (graph->node(ref) == nullptr || graph->node(ref)->kind != GCNodeKind::Func) {
                continue;
            }
            bool named = false;
            for (gc_node_ref_t closure : graph->closureNodes()) {
                named = named || closure == ref;
            }
            os << "FUNC graph=" << graph->name() << " node=" << ref
               << " normUsers=" << graph->view().users(ref, camel::graph::PortGroup::Normal).size()
               << " withUsers=" << graph->view().users(ref, camel::graph::PortGroup::Context).size()
               << " order="
               << (graph->view().predecessors(ref, camel::graph::EdgeKind::Order).size() +
                   graph->view().successors(ref, camel::graph::EdgeKind::Order).size())
               << " sync="
               << (graph->view().predecessors(ref, camel::graph::EdgeKind::Sync).size() +
                   graph->view().successors(ref, camel::graph::EdgeKind::Sync).size())
               << " closureNode=" << (named ? 1 : 0)
               << " unreadClosure=" << (camel::runtime::isUnreadClosure(*graph, ref) ? 1 : 0)
               << "\n";
        }
    }
    // What the sweep took, by kind: the count that says extending the kinds it takes is doing work
    // rather than leaving every graph it was written for alone (an assertion about one case can say
    // "the closure is gone", never how many nodes in all went).
    os << "SWEEP func=" << camel::passes::generic::sweepRemovalsOf(camel::runtime::GCNodeKind::Func)
       << " call=" << camel::passes::generic::sweepRemovalsOf(camel::runtime::GCNodeKind::Call)
       << " gate=" << camel::passes::generic::sweepRemovalsOf(camel::runtime::GCNodeKind::Gate)
       << " oper=" << camel::passes::generic::sweepRemovalsOf(camel::runtime::GCNodeKind::Oper)
       << "\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(deadWriteKernel, kDeadWriteTestPass, camel::execute::makePass<DeadWriteTestPass>());