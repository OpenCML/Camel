// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A graph a rewrite encoded and no program bound is released by the collector (a debt of the
 * graph store's release rules): a pass that specializes a call encodes a graph version on the way,
 * and a commit may replace it with a copy of its own before anything binds it. The version no
 * program holds must not outlive the pass in the graph space.
 *
 * The pass encodes a large graph into a session's work table (what a specialization is), shows
 * that a collection during the pass keeps it (the drafts still reach it), and then, with the
 * session gone and nothing bound, that the collection after the settle frees it. Prints
 * "GRAPH_RELEASE alive=<0|1> freed=<0|1> encoded=<bytes> before=<bytes> after=<bytes>".
 */

#include "camel/passes/test/graph_release.h"

#include "camel/execute/pass/registration.h"
#include "camel/passes/test/anchor.h"
#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"

using camel::passes::test::anchorNode;
using camel::passes::test::blankNode;

const Function *GraphReleaseTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program->root() == nullptr) {
        return passResultFunction(program);
    }
    const size_t before = camel::core::mm::graphSpace().usage().usedBytes;
    GCGraph *encoded   = nullptr;
    size_t afterEncode = before;
    bool alive         = false;
    {
        RuntimeGraphDraftSession session(context_, program);
        // The graph is the transaction's: the test builds in it and encodes from it, and names
        // no storage of its own.
        auto transaction = GraphTransaction::decode(*program, program->root());
        auto &draft      = transaction->edit();
        draft.setId(context_->graphIds().allocate());
        // A graph big enough to show in the space: a specialization of a graph that is inlined
        // is of the graph it specializes, which is not small either.
        for (size_t i = 0; i < 20000; ++i) {
            blankNode(*transaction);
        }
        encoded    = draft.encode("test$unbound", "test$unbound");
        afterEncode = camel::core::mm::graphSpace().usage().usedBytes;
        session.adoptGraph(encoded);
        // A collection while the pass runs must keep it: the session's drafts reach it.
        context_->collectRuntimeGraphs();
        alive = camel::core::mm::graphSpace().isAllocated(encoded);
    }
    // The pass is over and nothing bound it: the collector may have it.
    context_->settleRuntimeGraphs(program);
    context_->collectRuntimeGraphs();
    const bool freed = !camel::core::mm::graphSpace().isAllocated(encoded);
    const size_t after = camel::core::mm::graphSpace().usage().usedBytes;
    os << "GRAPH_RELEASE alive=" << (alive ? 1 : 0) << " freed=" << (freed ? 1 : 0)
       << " encoded=" << (afterEncode - before) << " before=" << before << " after=" << after
       << "\n";

    // Two commits of one session, with a collection between: the first commit delivers a copy
    // of the graph the session made, so the session's book must name that copy for the second
    // commit; the old graph no longer has an owner and the collection after the settle frees it.
    {
        RuntimeGraphDraftSession session(context_, program);
        GCGraph *made = nullptr;
        {
            auto transaction = GraphTransaction::decode(*program, program->root());
            auto &draft      = transaction->edit();
            draft.setId(context_->graphIds().allocate());
            blankNode(*transaction);
            made = draft.encode("test$made", "test$made");
        }
        session.noteMadeGraph(made);
        const Program *first = session.commit();
        const GCGraph *copy  = nullptr;
        size_t madeCount     = 0;
        if (first != nullptr && camel::runtime::ProgramGraphHold(*first).hasMadeRecord()) {
            for (const GCGraph *graph : first->graphs()) {
                if (graph != nullptr && graph->madeByPass()) {
                    copy = graph;
                    ++madeCount;
                }
            }
        }
        const bool namesCopy = copy != nullptr && madeCount == 1 &&
                               session.madeGraphs().size() == 1 &&
                               session.madeGraphs().front() == copy;
        context_->settleRuntimeGraphs(first);
        context_->collectRuntimeGraphs();
        const bool oldFreed = !camel::core::mm::graphSpace().isAllocated(made);
        bool kept = false;
        if (copy != nullptr && namesCopy) {
            const Program *second = session.commit();
            if (second != nullptr && camel::runtime::ProgramGraphHold(*second).hasMadeRecord()) {
                for (const GCGraph *graph : second->graphs()) {
                    if (graph == copy && graph->madeByPass()) {
                        kept = true;
                        break;
                    }
                }
            }
        }
        // The settle above holds the program it kept until the pass ends; settle the pass's
        // original program here so the scenario leaves no copy behind in the graph space.
        context_->settleRuntimeGraphs(program);
        context_->collectRuntimeGraphs();
        os << "TWO_COMMIT old_freed=" << (oldFreed ? 1 : 0)
           << " session_copy=" << (namesCopy ? 1 : 0) << " kept=" << (kept ? 1 : 0) << "\n";
    }
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(graphReleaseKernel, kGraphReleaseTestPass, camel::execute::makePass<GraphReleaseTestPass>());