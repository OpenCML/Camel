// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: prints the shape of every graph of the program, the semantic bodies of the
 * `#impl` functions included (they are usually not reachable from the root, so `std::gir` does
 * not show them). `IMPL body <name>` marks a graph Program::implBodies returns; then one
 * `IMPL node` line per node, label and inputs, so two graphs can be compared node by node.
 */

#include "impl_body.h"

#include "camel/core/node_attrs.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/trans/gir_metadata.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <format>
#include <span>
#include <vector>

namespace {

std::string inputList(const camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    std::string inputs;
    const auto append = [&](std::span<const camel::runtime::gc_node_ref_t> refs) {
        for (const camel::runtime::gc_node_ref_t input : refs) {
            inputs += inputs.empty() ? "" : ",";
            inputs += std::to_string(input);
        }
    };
    append(graph.normInputsOf(ref));
    append(graph.withInputsOf(ref));
    return inputs;
}

} // namespace

const Function *ImplBodyTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    std::vector<camel::runtime::GCGraph *> graphs = program->graphs();
    std::sort(graphs.begin(), graphs.end(), [](const auto *a, const auto *b) {
        return a->name() < b->name();
    });
    os << std::format("IMPL bodies {}\n", program->implBodies().size());
    for (auto *graph : graphs) {
        os << std::format(
            "IMPL graph {} body={} nodes={} edges={}\n",
            graph->name(),
            graph->isImplBody() ? "yes" : "no",
            graph->storedNodeCount(),
            graph->edgeCount());
        if (graph->regionCount() > 0 &&
            graph->region(0)->attrs != camel::core::attr::kNoAttrs) {
            os << std::format(
                "IMPL attrs {} {}\n",
                graph->name(),
                camel::core::attr::text(graph->region(0)->attrs));
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const camel::runtime::GCNode &node = **it;
            os << std::format(
                "IMPL node {} {} {} {} in={}\n",
                graph->name(),
                it.ref(),
                camel::passes::gir::recordType(*graph, it.ref()),
                camel::passes::gir::recordLabel(*program, graph, it.ref(), node),
                inputList(*graph, it.ref()));
        }
    }
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(implBodyKernel, kImplBodyTestPass, camel::execute::makePass<ImplBodyTestPass>());

