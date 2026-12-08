// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// The one place that pairs a view with the graph it is the view of.
///
/// Everything the debugger reads, it reads through the view (camel/graph/graph_view.h): a frame,
/// the index and the walks hold the view and nothing else. Two questions a reader of the running
/// program asks are not the view's -- where in the graph a node sits (the execution site a
/// diagnostic names) and the JSON dump of the graph it is stopped in -- and they are answered
/// where they are asked, by pairing the view with its graph here, rather than by the view growing
/// a second face or a frame keeping a second handle.
///
/// The pass pipeline's own boundary stops are not this case: the pipeline hands its hook the graph
/// a pass made, before anything reads it, and that hook is the representation's by definition.
///
/// `GraphHandle` is deliberately `Program`'s own answer and not a written type: naming the
/// representation type in this file would make this file one more place to change when the
/// representation changes, which is exactly what reading through the view avoids.

#include "camel/core/context/context.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/program.h"

#include <type_traits>
#include <utility>

namespace debugger::core::pairing {

/// What `Program::graphs()` hands out: the graph itself. Not named here (see above).
using GraphHandle = std::remove_reference_t<
    decltype(std::declval<const camel::runtime::Program &>().graphs().front())>;

/// Which program holds the graph `view` is the view of, and the graph itself. A graph makes its
/// view once and keeps it, so the view's address names the graph; a program holds a graph by its
/// identity, so the question is answered by handing each program the graph.
///
/// The program the run was given is asked first: a stop is in it unless something else is running.
/// A transform is that something else -- `grad` and `with_grad` are pass pipelines run from inside
/// the program, so they build a program of their own and schedule that -- and the debugger stands
/// in the graphs of that program while it runs. Null when no program the context holds has a graph
/// whose view this is (a graph of an earlier run, of another context): the caller says so rather
/// than following the null.
inline GraphHandle
graphOf(const camel::core::context::context_ptr_t &ctx, const camel::graph::GraphView *view) {
    if (ctx == nullptr || view == nullptr) {
        return nullptr;
    }
    if (const camel::runtime::Program *program = ctx->runtimeProgram()) {
        for (GraphHandle graph : program->graphs()) {
            if (graph != nullptr && &graph->view() == view) {
                return graph;
            }
        }
    }
    GraphHandle found = nullptr;
    ctx->forEachRuntimeProgram([&](const camel::runtime::Program &program) {
        if (found != nullptr) {
            return;
        }
        for (GraphHandle graph : program.graphs()) {
            if (graph != nullptr && &graph->view() == view) {
                found = graph;
                return;
            }
        }
    });
    return found;
}

/// The view of a graph: the face a reader is given.
template <typename Handle> inline const camel::graph::GraphView *viewOf(Handle graph) {
    return graph == nullptr ? nullptr : &graph->view();
}

} // namespace debugger::core::pairing