// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: reads the three questions the seal asks about a local resource port, by making the
 * port the case's function shapes and committing (see the header for what the three graphs are).
 *
 * The graphs are picked by name: every graph whose name starts with `lp_` is one of the three, and
 * every other graph is left alone, so the case says which shape it wants by naming its functions
 * and this pass needs no parameter.
 *
 * What is read per graph is the commit's own answer -- `the commit published it`, or the seal's
 * message -- and not a second copy of the rules, which is what the refusal is.
 */

#include "camel/passes/test/local_port.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"

#include <algorithm>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

/// The graphs of the case, in name order: the pass reads one commit per graph, so a graph whose
/// name is not one of them is not touched.
std::vector<camel::runtime::GCGraph *> caseGraphs(const camel::runtime::Program *program) {
    std::vector<camel::runtime::GCGraph *> graphs = program->graphs();
    std::erase_if(graphs, [](const camel::runtime::GCGraph *graph) {
        return graph == nullptr || !std::string_view(graph->name()).starts_with("lp_");
    });
    std::sort(graphs.begin(), graphs.end(), [](const auto *a, const auto *b) {
        return a->name() < b->name();
    });
    return graphs;
}

/// The node the commit is asked to make the local resource: the last ordinary port when the graph
/// has one, and the node it hands on when it has none -- a graph with no port has no port to name,
/// which is the shape `lp_none` reads.
camel::runtime::gc_node_ref_t portToName(const camel::runtime::GCGraph &graph) {
    if (!graph.normPorts().empty()) {
        return graph.normPorts().back();
    }
    return graph.exitNodeRef();
}

/// The graph of a program by name, for reading back what a commit published: the commit's program is
/// a new one, so the graph this pass edited may be a different object than the one it answers with.
const camel::runtime::GCGraph *
graphByName(const camel::runtime::Program *program, std::string_view name) {
    if (program == nullptr) {
        return nullptr;
    }
    for (const camel::runtime::GCGraph *graph : program->graphs()) {
        if (graph != nullptr && std::string_view(graph->name()) == name) {
            return graph;
        }
    }
    return nullptr;
}

} // namespace

const camel::runtime::Program *
LocalPortTestPass::apply(const camel::runtime::Program *program, std::ostream &out) {
    if (program == nullptr) {
        return program;
    }
    out << "local_port: the seal asks it (`validateRuntimeLocalPorts`, src/runtime/graph.cpp), and "
           "the commit is the reader\n"
        << std::flush;
    for (camel::runtime::GCGraph *graph : caseGraphs(program)) {
        const camel::runtime::gc_node_ref_t port = portToName(*graph);
        out << "local_port: " << graph->name() << " names node " << port
            << " as its local resource port\n"
            << std::flush;
        // A session per graph: a refusal leaves the graph it did not publish as it was, and the next
        // graph is read from the program the refusals before it left alone.
        camel::runtime::RuntimeGraphDraftSession session(context_, program);
        try {
            session.edit(graph).edit().setLocalPort(port);
            const camel::runtime::Program *committed = session.commit();
            // What the seal could see, read back from the graph the commit published: the port list,
            // the node it names and who reads it. A commit that published a port the seal would
            // refuse is a distance between what this pass set and what the encode carried.
            const camel::runtime::GCGraph *after = graphByName(committed, graph->name());
            const std::span<const camel::runtime::gc_node_ref_t> ports =
                after != nullptr ? after->localPorts()
                                 : std::span<const camel::runtime::gc_node_ref_t>{};
            out << "local_port: " << graph->name() << " read back ports=" << ports.size();
            if (!ports.empty() && after != nullptr) {
                const camel::runtime::GCNode *named = after->node(ports.front());
                out << " node=" << ports.front() << " kind="
                    << (named != nullptr ? static_cast<int>(named->kind) : -1)
                    << " readers=" << after->normUsersOf(ports.front()).size();
            }
            out << '\n' << std::flush;
            out << "local_port: " << graph->name() << ": the commit published it\n" << std::flush;
        } catch (const std::runtime_error &refused) {
            out << "local_port: " << graph->name() << ": refused at the commit: " << refused.what()
                << '\n'
                << std::flush;
        }
    }
    return program;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. The name is the constant its own header declares, so
/// the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(localPortKernel, kLocalPortTestPass, camel::execute::makePass<LocalPortTestPass>());

