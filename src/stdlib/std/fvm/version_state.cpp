// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The bytecode engine's state about a graph version (version_state.h), and the pc form of the
 * --gc-check anchor, which reads it.
 */

#include "version_state.h"

#include "camel/core/frame_layout.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <mutex>
#include <stdexcept>

namespace camel::runtime {

namespace {

/// One lock for every version's first compile, held only while the fill happens: a version is
/// compiled for the first time once, so a program that compiles versions from several threads pays
/// a contended lock on the fills and nothing on the loads every later read takes.
std::mutex &engineStateFillMutex() {
    static std::mutex mutex;
    return mutex;
}

} // namespace

std::mutex &jitCompileMutex() {
    static std::mutex mutex;
    return mutex;
}

/// The state of `graph`'s version: made on the first ask and kept in the version's own frame record
/// (`FrameLayout::engineState` and the owner beside it), which `GCGraph` makes with the graph,
/// frees in `~GCGraph`, and a collection never moves (camel/core/frame_layout.h).
///
/// This is the whole lifetime story, and it is why there is no table here any more. A version that
/// dies takes its state with it, and the state is what owns the bytecode range and the JIT entry
/// made for that version; the range goes back to the code space and the entry is cleared when the
/// state dies, which is the moment the version dies. Nothing has to be swept, no key can survive
/// its version to be met again under a reused address, and the answer for a version is reached from
/// the version itself in two loads.
///
/// **The order inside `~FrameLayout` is the guarantee.** Members die in reverse order of
/// declaration: `engineState` first, so nothing can reach the state through the record afterwards;
/// then `engineStateOwner`, which deletes the state, which destroys `codeLease`, whose `onRelease`
/// asks the JIT cache to forget the entry (`fastvm.cpp#attachJitEntry`). The graph object is in the
/// middle of its own destructor at that point, and the hook touches only the JIT cache, held
/// weakly, never the graph -- so the release runs before the version's memory is gone and after
/// nothing can reach it, which is the whole of the use-after-free argument.
FastVmVersionState &fastVmStateOf(const GCGraph &graph) {
    const FrameLayout *layout = graph.frameLayout();
    if (layout == nullptr) {
        // Every graph makes its record in its constructor (`frameLayout_ = new FrameLayout`), so a
        // graph without one is a broken invariant, not a case to answer silently. The message names
        // the graph: a record is also what its frames are made from, so a graph without one does
        // not run, and whoever reads the message needs the name to find which graph that was.
        throw std::logic_error(
            "graph version '" + graph.name() + "' has no frame record to keep its engine state in");
    }
    if (const void *found = layout->engineState.load(std::memory_order_acquire)) {
        return *static_cast<FastVmVersionState *>(const_cast<void *>(found));
    }
    std::lock_guard lock(engineStateFillMutex());
    if (const void *found = layout->engineState.load(std::memory_order_relaxed)) {
        return *static_cast<FastVmVersionState *>(const_cast<void *>(found));
    }
    auto *state = new FastVmVersionState{};
    layout->engineStateOwner =
        std::shared_ptr<void>(state, [](void *p) { delete static_cast<FastVmVersionState *>(p); });
    layout->engineState.store(state, std::memory_order_release);
    return *state;
}

FastVmCodeEntry &
fastVmCompileEntryOf(const GCGraph &graph, const Program &program, const EnvTableSet *tables) {
    FastVmCodeEntry &entry =
        fastVmStateOf(graph).ensureEntryForCompile(&program, tables, environmentTableEpoch());
    // The compiler is about to clear and fill the entry's compiler tables. A run on another
    // thread must not read them until the bytecode range is published and `ready` is set again.
    entry.ready.store(false, std::memory_order_release);
    return entry;
}

void noteCountedCreationAt(const void *graph, size_t pc, uint64_t boxes) noexcept {
    if (graph == nullptr || boxes == 0) {
        return;
    }
    try {
        const FastVmVersionState &state = fastVmStateOf(*static_cast<const GCGraph *>(graph));
        gc_node_ref_t node              = kInvalidNodeRef;
        if (const FastVmCodeEntry *entry = state.entryAtPc(pc)) {
            if (pc >= entry->countedEntryPc) {
                const auto row = entry->nodeAtPc.find(pc - entry->countedEntryPc);
                if (row != entry->nodeAtPc.end()) {
                    node = row->second;
                }
            }
        }
        noteCountedCreationForNode(graph, node, boxes);
    } catch (...) {
        // The anchor reports and never decides (camel/runtime/exec_plan.h): a version whose plan
        // cannot be found to name the node reports nothing about it and lets the run go on.
        return;
    }
}

} // namespace camel::runtime
