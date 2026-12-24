// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The bytes a frame occupies, as the answers that must be one number. Three readings of the same
 * fact are taken on purpose -- the graph's, the frame store's, and the size the frame layout
 * cached -- and none of them is something a program can read back: the frame pool hands out a frame
 * the layout says is `n` bytes and the next frame starts `n + 1` bytes along, so a program that runs
 * at all still runs, and what shows the mistake is a comparison of the numbers, not a behaviour.
 *
 *   1. `GCGraph::frameSize()` (kernel/runtime/graph.cpp#GCGraph::frameSize) -- the graph's number,
 *      made over the size of its own runtime data tuple.
 *   2. `ActiveFrameStore::frameBytesOf(layout)` (core/context/frame.h#ActiveFrameStore::frameBytesOf)
 *      -- the store's number for the layout this graph finalized, made over that layout's runtime
 *      data tuple, which is the table the frame pool hands frames out by.
 *   3. `layout->frameSize` -- the size the layout cached when it was finalized
 *      (kernel/runtime/graph.cpp#GCGraph), which is the field a frame and the frame pool step by.
 *
 * What the comparisons are worth is the tables they read, not the arithmetic: the formula itself is
 * written once (`ActiveFrameStore::frameBytesOf`), so all three readings move together when it
 * changes, and a wrong constant is invisible to them. What they do catch is a graph and a layout
 * disagreeing about how many slots a frame has (two different tuple types), and a cached size that
 * is not the one the layout's tuple makes. The value itself is pinned absolutely by the plan entry
 * that runs this pass -- `handoff.plan.toml`, `frame.bytes` -- which reads the header, the slot
 * size and the unreturned-copy count tail off the printed numbers.
 *
 * The pass prints one line per graph with a final layout, and the two comparisons are `GUARD`s: a
 * disagreement stops the run and names both numbers, because a plan can only pin a number that
 * something refuses to let differ.
 *
 * Prints `FRAME_BYTES graph=<name> slots=<n> size=<n> frame_bytes_of_layout=<n> cached=<n>
 * borrowed=<yes|no> loop_owned=<n>` per graph, then `FRAME_BYTES checked=<n> agree=yes`.
 */

#include "camel/passes/test/frame_bytes.h"

#include "camel/core/context/frame.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/utils/assert.h"

#include <format>
#include <ostream>

namespace {

using camel::core::context::ActiveFrameStore;

} // namespace

const Function *FrameBytesTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        os << "FRAME_BYTES no_program\n";
        return passResultFunction(program);
    }
    size_t checked = 0;
    for (GCGraph *graph : program->graphs()) {
        if (graph == nullptr) {
            continue;
        }
        const FrameLayout *layout = graph->frameLayout();
        // A graph with no runtime data has no frame to talk about: its layout is not final and
        // caches 0, and `frameBytesOf` refuses it by design. Nothing to compare.
        if (layout == nullptr || !layout->finalized) {
            continue;
        }
        const size_t slots      = layout->runtimeDataType->size();
        const size_t graphBytes = graph->frameSize();
        const size_t storeBytes = ActiveFrameStore::frameBytesOf(layout);
        const size_t cached     = layout->frameSize;
        GUARD(
            graphBytes == storeBytes,
            std::format(
                "A runtime graph's frame size and the bytes the frame store computes for its "
                "layout are two numbers: {} from GCGraph::frameSize() (graph '{}'), {} from "
                "ActiveFrameStore::frameBytesOf.",
                graphBytes,
                layout->name,
                storeBytes));
        GUARD(
            cached == graphBytes,
            std::format(
                "A runtime graph's layout caches a frame size the graph does not answer: {} cached "
                "(graph '{}'), {} from GCGraph::frameSize().",
                cached,
                layout->name,
                graphBytes));
        os << "FRAME_BYTES graph=" << layout->name << " slots=" << slots << " size=" << graphBytes
           << " frame_bytes_of_layout=" << storeBytes << " cached=" << cached
           << " borrowed=" << (layout->loopBorrowedFlags ? "yes" : "no")
           << " loop_owned=" << layout->loopOwnedSlots << "\n";
        ++checked;
    }
    GUARD(
        checked > 0,
        "A program with no finalized graph frame layout compared nothing: the reading would be "
        "empty and the plan would pin nothing.");
    os << "FRAME_BYTES checked=" << checked << " agree=yes\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace

CAMEL_PASS_KERNEL(frameBytesKernel, kFrameBytesTestPass, camel::execute::makePass<FrameBytesTestPass>());