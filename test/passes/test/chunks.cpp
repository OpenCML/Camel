// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Adds a node to the largest graph of the program and commits: the new version has to share every
 * node chunk but the last with the old one. Prints "CHUNKS shared=<n> of <m> ..." for the test
 * plan. (A change of a source position is not a change of content: the commit would keep the
 * old version.)
 */

#include "camel/passes/test/chunks.h"

#include "camel/execute/pass/registration.h"
#include "camel/passes/test/anchor.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/program.h"

using camel::passes::test::anchorNode;
using camel::passes::test::blankNode;

const Function *ChunksTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    GCGraph *largest = nullptr;
    for (auto *graph : program->graphs()) {
        if (largest == nullptr || graph->nodeCount() > largest->nodeCount()) {
            largest = graph;
        }
    }
    if (largest == nullptr || largest->nodeCount() == 0) {
        return passResultFunction(program);
    }
    // A node nothing reads, after the others.
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction = session.edit(largest);
    const gc_node_ref_t edited = blankNode(transaction);
    const Program *next = session.commit();

    const auto *after    = next->graph(largest->id());
    const auto *before   = largest->nodePayload();
    const auto *now      = after ? after->nodePayload() : nullptr;
    size_t shared        = 0;
    for (gc_cnt_t c = 0; before && now && c < before->chunkCount && c < now->chunkCount; ++c) {
        shared += before->chunks[c] == now->chunks[c];
    }
    os << "CHUNKS shared=" << shared << " of " << (before ? before->chunkCount : 0)
       << " nodes=" << largest->nodeCount() << " edited_chunk=" << (edited >> kNodeChunkShift)
       << "\n";
    return passResultFunction(next);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(chunksKernel, kChunksTestPass, camel::execute::makePass<ChunksTestPass>());