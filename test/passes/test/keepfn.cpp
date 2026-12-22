// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A function value of the heap keeps its Program: the pass makes one of the largest graph, has
 * the program replaced by a commit, collects the graph space between passes, and reads through
 * the function value. It then drops the value and collects again, and reads whether the program
 * went with it. Prints "KEEPFN alive=<0|1> freed=<0|1> graph=<name>" for the test plan.
 */

#include "camel/passes/test/keepfn.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/test/anchor.h"
#include "camel/runtime/draft_session.h"

using camel::passes::test::anchorNode;
using camel::passes::test::blankNode;

const camel::runtime::Program *
KeepFnTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    GCGraph *largest = nullptr;
    for (auto *graph : program->graphs()) {
        if (largest == nullptr || graph->nodeCount() > largest->nodeCount()) {
            largest = graph;
        }
    }
    if (largest == nullptr) {
        return program;
    }
    // A program the pipeline made (not the one the context was given), then the function value
    // of its graph, then the program that replaces it: the session that made `middle` ends before
    // the value is made, so from then on the value's graph hold is the only thing that keeps
    // `middle` -- under count mode a value is not traced, and without the hold the programs that
    // replace it would leave it with no holder at all.
    const Program *middle = nullptr;
    GCGraph *edited       = nullptr;
    {
        RuntimeGraphDraftSession first(context_, program);
        blankNode(first.edit(largest));
        middle = first.commit();
        context_->settleRuntimeGraphs(middle);
        edited = middle->graph(largest->id());
    }

    auto &heap = camel::core::mm::autoSpace();
    auto *emptyClosure =
        camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{});
    auto *function = ::Function::create(middle, edited, emptyClosure, heap);

    const Program *next = nullptr;
    bool alive          = false;
    std::string graphName;
    {
        camel::core::mm::RootHandle held(heap, function, edited->funcType(), "test::keepfn");

        RuntimeGraphDraftSession second(context_, middle);
        blankNode(second.edit(edited));
        next = second.commit();
        context_->settleRuntimeGraphs(next);
        context_->collectRuntimeGraphs();

        const auto *kept  = held.getAs<::Function>();
        const auto *graph = kept->graph();
        alive = camel::core::mm::graphSpace().isAllocated(
                    const_cast<Program *>(kept->program())) &&
                graph != nullptr && kept->program()->contains(graph);
        graphName = graph != nullptr ? graph->name() : "?";
    }

    // The value is let go and collected again: the hold it took on `middle` is given back with
    // it, so the program is freed. A held program that outlives the value that held it would leak
    // one program per committed function value; under mark-sweep the value's own sweep returns
    // the hold, so the collection that frees `middle` is the one after that.
    function->releaseCount();
    context_->collectRuntimeGraphs();
    heap.majorGC();
    context_->collectRuntimeGraphs();
    const bool freed = !camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(middle));
    os << "KEEPFN alive=" << (alive ? 1 : 0) << " freed=" << (freed ? 1 : 0)
       << " graph=" << graphName << "\n";
    return next;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(keepFnKernel, kKeepFnTestPass, camel::execute::makePass<KeepFnTestPass>());