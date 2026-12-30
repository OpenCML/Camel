// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Moves the body of a loop that is in a branch arm out of the arm (a second LoopBody region in
 * the body of the graph) and commits, then prints whether the commit accepted it:
 *   ARM_LOOP_REGIONS refused: Runtime graph 'maybe' breaks the branch-arm invariant: LOOP 8 is in
 *   arm 0 of PICK 3 (region 1) but its body region 4 is a region of the body (region 0): ...
 */

#include "camel/passes/test/arm_loop_regions.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/program.h"

#include <exception>

namespace {

using namespace camel::runtime;

/// The first live LOOP that runs in a branch arm, with the body region it has there.
struct ArmLoop {
    GCGraph *graph         = nullptr;
    gc_node_ref_t loop     = kInvalidNodeRef;
    uint32_t bodyRegion    = 0;
};

ArmLoop findArmLoop(const Program *program) {
    for (auto *graph : program->graphs()) {
        if (!graph->hasNodePayload()) {
            continue;
        }
        const ControlRegions regions(*graph);
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            if (!*it || (*it)->kind != GCNodeKind::Loop) {
                continue;
            }
            const auto parts = regions.loopPartsOf(it.ref());
            if (parts[1] == 0 || regions.controlOf(it.ref()) == 0) {
                continue;
            }
            return ArmLoop{graph, it.ref(), parts[1]};
        }
    }
    return {};
}

} // namespace

const Function *ArmLoopRegionsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    const ArmLoop found = findArmLoop(program);
    if (found.graph == nullptr) {
        os << "ARM_LOOP_REGIONS none\n";
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    auto &draft = session.edit(found.graph).edit();
    // The same loop, with a body region in the body of the graph instead of in the arm it runs in.
    // A control region's result is the value its owner reads from it (the LOOP reads its body's
    // result as a With input), so the second body region carries the original body's result:
    // where the region lies is the only thing wrong with it.
    const uint32_t secondBody =
        draft.addRegion(GCRegionKind::LoopBody, 0, found.loop, 0);
    draft.setRegionResult(secondBody, found.graph->region(found.bodyRegion)->result);
    try {
        const Program *next = session.commit();
        os << "ARM_LOOP_REGIONS accepted\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "ARM_LOOP_REGIONS refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(armLoopRegionsKernel, kArmLoopRegionsTestPass, camel::execute::makePass<ArmLoopRegionsTestPass>());