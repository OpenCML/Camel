// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The bytecode engine's state about a graph version (version_state.h), and the pc form of the
 * --gc-check anchor, which reads it.
 */

#include "version_state.h"

#include <mutex>

namespace camel::runtime {

namespace {

struct VersionSlot {
    /// Weak on purpose: the store owns the plan, and a state entry must not keep a version alive
    /// after its graph is gone.
    std::weak_ptr<const ExecPlan> plan;
    FastVmVersionState state;
};

std::mutex &versionStatesMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<const ExecPlan *, VersionSlot> &versionStates() {
    static std::unordered_map<const ExecPlan *, VersionSlot> states;
    return states;
}

/// The table size at which the entries whose plan is gone were last dropped.
///
/// Dropping them on every miss walks the whole table. While the table is small that walk is cheap
/// and it is also the moment a dead version's bytecode range goes back and its JIT entry is cleared
/// (`CodeLease::onRelease`, in `fastvm.cpp#attachJitEntry`), so it must keep happening promptly:
/// measured on `graph_space_grad.cml` with a one-megabyte graph space, a run whose versions die
/// faster than they are made keeps a table of a few hundred entries and is unaffected either way.
///
/// What the walk cannot afford is a large table of live entries: a program that builds versions
/// faster than the collector frees them has a table that cannot shrink, so the walk finds nothing
/// and costs the table size anyway, on every miss. Measured on the same program with the default
/// graph space: the same gradient graph compiled per version at 62 us while 500 versions had been
/// compiled, and at 425 us at 4000 -- the walk paid O(versions so far) per compile, O(n^2) over the
/// run. Above `kSweepWhileSmall` entries the walk therefore waits for the table to double, which is
/// O(1) amortised per insertion and leaves the dead entries of at most twice the live set
/// unreleased, a bound the graph space's own limit already keeps.
size_t &sweptAtSize() {
    static size_t size = 0;
    return size;
}

/// Below this many entries the walk runs on every miss, as it always did.
constexpr size_t kSweepWhileSmall = 1024;

/// Whether this miss is a walk: always while the table is small, and above that when it has
/// doubled since the last walk.
bool sweepDue(size_t size) {
    if (size < kSweepWhileSmall) {
        return true;
    }
    return size >= sweptAtSize() * 2;
}

} // namespace

FastVmVersionState &fastVmStateOf(const GCGraph &graph) {
    const std::shared_ptr<const ExecPlan> plan = execPlanOf(graph);
    std::lock_guard lock(versionStatesMutex());
    auto &states = versionStates();
    auto found   = states.find(plan.get());
    if (found != states.end() && found->second.plan.lock() != plan) {
        // The address of a plan the store freed, handed to this one. The entry belongs to an
        // earlier plan at that address; answering it would report code this version never made.
        states.erase(found);
        found = states.end();
    }
    if (found == states.end()) {
        // The versions whose plan is gone end here: their state, and the bytecode range it kept.
        // Whether this miss is one that walks the table is `sweepDue`, above.
        if (sweepDue(states.size())) {
            // Recorded before the walk, so the next due point is twice the size this walk saw.
            sweptAtSize() = states.size();
            std::erase_if(states, [](const auto &item) { return item.second.plan.expired(); });
        }
        found = states.emplace(plan.get(), VersionSlot{plan, FastVmVersionState{}}).first;
    }
    return found->second.state;
}

void noteCountedCreationAt(const void *graph, size_t pc, uint64_t boxes) noexcept {
    if (graph == nullptr || boxes == 0) {
        return;
    }
    try {
        const FastVmVersionState &state = fastVmStateOf(*static_cast<const GCGraph *>(graph));
        gc_node_ref_t node              = kInvalidNodeRef;
        if (pc >= state.countedEntryPc) {
            const auto row = state.nodeAtPc.find(pc - state.countedEntryPc);
            if (row != state.nodeAtPc.end()) {
                node = row->second;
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