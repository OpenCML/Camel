// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The counters the run-time diagnostics keep, one record per thread.
 *
 * Every addition is behind `if constexpr (camel::profile::kProfile)` at its call site, so a Release
 * build never reaches this file's code and emits neither the records nor the functions: the
 * discarded branch takes every reference with it. In a profile build a thread writes only its own
 * record -- a plain `uint64_t`, no atomic and no shared cache line -- and `totals()` adds the
 * records once, after the last call returned. That is what makes the counts safe to leave in an
 * interval being measured: the write stays on the thread that makes it.
 *
 * A record is registered the first time its thread counts something. Registration takes a lock,
 * but it happens once per thread; the counting itself never does.
 */

#pragma once

#include "camel/profile/build_mode.h"

#include <cstdint>
#include <mutex>
#include <vector>

namespace camel::profile::counters {

/// What one thread counted, summed over the run by `totals()`.
struct ThreadCounts {
    /// Operator calls that reached their plan (`camel/execute/operator_call.h`).
    std::uint64_t execPlanOf         = 0;
    /// Operator calls that found the plan already on the frame's record.
    std::uint64_t execPlanCacheHits  = 0;
    /// Asks that filled a record which already held another version's share.
    std::uint64_t planOwnerSwitches  = 0;
    /// Calls the interpreters offered to the fork hook (`std::prl`, handoff.cpp noteForkCall).
    std::uint64_t forkCalls          = 0;
    /// Of those, the ones the rule allows to fork at all.
    std::uint64_t forkUnbounded      = 0;
    /// Of those, the ones offered while more than one worker could take them.
    std::uint64_t forkIdle           = 0;
    /// Calls actually taken by another thread.
    std::uint64_t forkTaken          = 0;
    /// Calls that could not be taken because the pool had nothing to give.
    std::uint64_t forkBusy           = 0;
    /// Task graphs a scheduler scope started (`std::prl`, taskflow.cpp).
    std::uint64_t taskGraphs         = 0;
};

namespace detail {

struct Registry {
    std::mutex mutex;
    std::vector<ThreadCounts *> threads;
};

inline Registry &registry() {
    static Registry registry;
    return registry;
}

} // namespace detail

/// The calling thread's record. Made on first use and registered then, so a run that counts
/// nothing in a thread pays nothing for the thread and `totals()` never sees it.
inline ThreadCounts &thread() {
    static thread_local ThreadCounts *own = [] {
        auto *counts = new ThreadCounts();
        std::lock_guard lock(detail::registry().mutex);
        detail::registry().threads.push_back(counts);
        return counts;
    }();
    return *own;
}

/// Every thread's record, added. Called after the last call returned, by the line that prints.
inline ThreadCounts totals() {
    ThreadCounts sum;
    std::lock_guard lock(detail::registry().mutex);
    for (const ThreadCounts *counts : detail::registry().threads) {
        sum.execPlanOf += counts->execPlanOf;
        sum.execPlanCacheHits += counts->execPlanCacheHits;
        sum.planOwnerSwitches += counts->planOwnerSwitches;
        sum.forkCalls += counts->forkCalls;
        sum.forkUnbounded += counts->forkUnbounded;
        sum.forkIdle += counts->forkIdle;
        sum.forkTaken += counts->forkTaken;
        sum.forkBusy += counts->forkBusy;
        sum.taskGraphs += counts->taskGraphs;
    }
    return sum;
}

/// The difference between two totals, for a run that wants only what it did itself: a process that
/// runs several programs in a row (a plan run) keeps one registry, and each run subtracts the
/// reading it started from.
inline ThreadCounts since(const ThreadCounts &before, const ThreadCounts &now) {
    ThreadCounts delta;
    delta.execPlanOf = now.execPlanOf - before.execPlanOf;
    delta.execPlanCacheHits = now.execPlanCacheHits - before.execPlanCacheHits;
    delta.planOwnerSwitches = now.planOwnerSwitches - before.planOwnerSwitches;
    delta.forkCalls = now.forkCalls - before.forkCalls;
    delta.forkUnbounded = now.forkUnbounded - before.forkUnbounded;
    delta.forkIdle = now.forkIdle - before.forkIdle;
    delta.forkTaken = now.forkTaken - before.forkTaken;
    delta.forkBusy = now.forkBusy - before.forkBusy;
    delta.taskGraphs = now.taskGraphs - before.taskGraphs;
    return delta;
}

} // namespace camel::profile::counters