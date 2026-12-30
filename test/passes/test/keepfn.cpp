// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A function value of the heap keeps its graph and its environment table, not the Program it was
 * made in: the pass makes one of the largest graph, has the program replaced by a commit, collects
 * the graph space between passes, and reads through the function value -- its graph and its
 * environment table (the table the graph's function values carry). Under count mode the value is
 * a root of the graph space because the pass's count on it exceeds the references the constant
 * pools and the values they reach make; under mark-sweep the root handle traces it. The value's
 * trace keeps the graph and the table alive, and the Program it was made in is freed once the
 * runtime program moved on: a value names no Program. The pass then drops the value and collects
 * again, and reads whether the program went with it. Prints
 * "KEEPFN alive=<0|1> freed=<0|1> graph=<name> table=<0|1> read=<0|1>" for the plan.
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
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"

using camel::passes::test::anchorNode;
using camel::passes::test::blankNode;

const Function *KeepFnTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    // The largest graph a module table names: its function value carries a table (the table side
    // of the reading below), and the graph is an entry of the program's table set.
    GCGraph *largest = nullptr;
    GCGraph *fallback = nullptr;
    for (auto *graph : program->graphs()) {
        if (largest == nullptr || graph->nodeCount() > largest->nodeCount()) {
            if (program->enclosingTable(graph) != nullptr) {
                largest = graph;
            }
        }
        if (fallback == nullptr || graph->nodeCount() > fallback->nodeCount()) {
            fallback = graph;
        }
    }
    if (largest == nullptr) {
        largest = fallback;
    }
    if (largest == nullptr) {
        return passResultFunction(program);
    }
    // A program the pipeline made (not the one the context was given), then the function value
    // of its graph, then the program that replaces it: the session that made `middle` ends before
    // the value is made, so from then on the value's trace is what keeps its graph and table
    // alive -- under count mode the pass's count on the value makes it a root of the graph space
    // (no pool holds it), and under mark-sweep the root handle traces it; a build that left the
    // value unrooted would lose the graph at the collection. The Program `middle` is named by the
    // value no longer, and is freed when the second commit lets the runtime program move on.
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
    auto *function = ::Function::create(edited, emptyClosure, heap, middle->valueTable(edited));

    const Program *next = nullptr;
    bool alive          = false;
    bool tableAlive     = false;
    bool tableRead      = false;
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
        // The value names its graph, not a Program: the graph lives through the value's trace,
        // and `middle` (nothing else holds it) was freed when the runtime program moved on.
        alive = graph != nullptr &&
                camel::core::mm::graphSpace().isAllocated(const_cast<GCGraph *>(graph));
        graphName = graph != nullptr ? graph->name() : "?";
        // The table the value carries, read through the value itself: the root's closure reaches
        // it (count mode) and the trace reaches it (mark-sweep), so it is still allocated and one
        // of its entries still names an allocated graph. A table owned only by the replaced
        // Program's old table set would be dangling here.
        const EnvTable *table = kept->envTable();
        tableAlive = table != nullptr &&
                     camel::core::mm::graphSpace().isAllocated(const_cast<EnvTable *>(table));
        if (tableAlive) {
            for (const EnvEntry &entry : table->entries()) {
                const EnvEntry *found = table->findOwn(envEntryKey(entry.key));
                if (found != nullptr && found->graph != nullptr &&
                    camel::core::mm::graphSpace().isAllocated(found->graph)) {
                    tableRead = true;
                }
            }
        }
    }

    // The value is let go and collected again: the pass's count is given back with it, so the
    // value is no root anymore and its graph and table are freed with it. `middle` was already
    // freed when the runtime program moved on: no function value holds a program. Under
    // mark-sweep the value is swept by the collection that follows its release.
    function->releaseCount();
    context_->collectRuntimeGraphs();
    heap.majorGC();
    context_->collectRuntimeGraphs();
    const bool freed = !camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(middle));
    os << "KEEPFN alive=" << (alive ? 1 : 0) << " freed=" << (freed ? 1 : 0)
       << " graph=" << graphName << " table=" << (tableAlive ? 1 : 0)
       << " read=" << (tableRead ? 1 : 0) << "\n";
    return passResultFunction(next);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(keepFnKernel, kKeepFnTestPass, camel::execute::makePass<KeepFnTestPass>());