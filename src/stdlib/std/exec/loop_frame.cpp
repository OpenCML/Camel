// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The bodies of `loop_frame.h` that no other header calls: the give-back a run that unwinds owes
 * the loops it was still inside of, the frame a fault abandons, and the marking of the loop node
 * a faulted filter stops. All are on a path a run takes when it is already leaving, never in a
 * round, so the call this file costs is not paid where the interpreter runs.
 *
 * What a round calls stays in the header: `loopShapeOf`, `joinEachRound` and the templates are
 * inline there because a round pays for a call out of the interpreter, and a body it can see is
 * what that call costs.
 */

#include "camel/execute/loop_frame.h"

namespace camel::execute {

void markFilterFaulted(camel::core::context::Frame &frame, const camel::runtime::ExecLoop &loop) {
    if (const auto *graph = frame.graph(); graph != nullptr) {
        const auto plan = graph->execPlan();
        if (loop.position < plan->topo.size()) {
            markNodeFaulted(frame, plan->topo[loop.position]);
        }
    }
}

void giveBackOpenLoopsOfEveryFrame(
    camel::core::context::FramePool &pool, camel::core::context::Frame *first,
    bool parallelChains) {
    pool.foreachUnwinding(first, [parallelChains](camel::core::context::Frame *frame) {
        camel::runtime::applyRefEntriesOfOpenLoops(frame, parallelChains);
    });
}

void giveBackStoredRoot(camel::core::context::Frame &root, bool parallelChains) {
    camel::runtime::applyRefEntriesOfOpenLoops(&root, parallelChains);
    root.releaseHeldCounts();
}

void releaseWithOpenLoops(
    camel::core::context::FramePool &pool, camel::core::context::Frame *frame,
    bool parallelChains) {
    camel::runtime::applyRefEntriesOfOpenLoops(frame, parallelChains);
    if (pool.isActive(frame)) {
        frame->releaseHeldCounts();
        pool.release(frame);
    }
}

} // namespace camel::execute