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

#include <chrono>

#include <cstdint>
#include <mutex>
#include <vector>

namespace camel::profile::counters {

/// What one thread counted, summed over the run by `totals()`.
struct ThreadCounts {
    /// Operator calls that reached their plan (`camel/execute/operator_call.h`).
    std::uint64_t execPlanOf = 0;
    /// Operator calls that found the plan already on the frame's record.
    std::uint64_t execPlanCacheHits = 0;
    /// Asks that filled a record which already held another version's share.
    std::uint64_t planOwnerSwitches = 0;
    /// Scopes that asked the granularity question (`std::prl`; legacy, the single bytecode path
    /// asks no scopes, so this stays 0): every scope with something to split, counted before
    /// `fanout_all` is read.
    std::uint64_t grainAsked = 0;
    /// Of those, the ones a free worker took: the reservation held, and the scope runs as a task
    /// graph on another thread.
    std::uint64_t grainTaken = 0;
    /// Of those, the ones no worker was free for: the scope runs in place, on the thread that
    /// reached it.
    std::uint64_t grainInPlace = 0;
    /// Scopes `fanout_all` handed out without asking (`std::prl`, the comparison reading; legacy
    /// and 0 on the single bytecode path): counted as asked and as forced, never as taken or in
    /// place, so `taken + in_place + forced == asked` and a reader can subtract them to see what
    /// the pool itself answered.
    std::uint64_t grainForced = 0;
    /// Repetitions offered to the bytecode repetition scheduler: one count for every EACH or
    /// cuttable LOOP with more than one round, before any thread is asked for a range.
    std::uint64_t eachAsked = 0;
    /// Ranges of those repetitions another thread took and ran a round of.
    std::uint64_t eachTaken = 0;
    /// Halves a thread cut off a range's end (a successful compare-and-exchange on `end`).
    std::uint64_t eachSplit = 0;
    /// Nanoseconds this thread spent waiting for the task graphs of a scope it started
    /// (`std::prl`; legacy, the single bytecode path starts none, so this stays 0): the other half
    /// of the granularity reading -- busy time, the scopes it started, and the wait that nothing
    /// else explains.
    std::uint64_t joinWaitNs = 0;
    /// Task graphs a scheduler scope started (`std::prl`; legacy, 0 on the single bytecode path).
    std::uint64_t taskGraphs = 0;
    /// Nanoseconds this thread spent running work, counted where the work runs: a chunk of an
    /// element call, or a hosted call the hand-off ran here. What is left of a thread's life is not
    /// visible here: the worker's own wait for its next task is inside the executor this tree does
    /// not own, so a reader sees busy time per thread and derives the rest.
    std::uint64_t busyNs = 0;
    /// Frames this thread took from, and gave back to, a frame pool (`std::prl`).
    std::uint64_t frameTake = 0;
    std::uint64_t frameGive = 0;
    /// Takes that found this thread's list of a graph's frames empty (a refill from the graph's
    /// list, under the graph's mutex), and gives that found the list full (a push back, under the
    /// same mutex): the only two points of this pool that can block.
    std::uint64_t frameListEmpty = 0;
    std::uint64_t frameListOver  = 0;
    /// Times this thread waited for the collector to release the world (`std::prl`): the gate's one
    /// blocking point.
    std::uint64_t gcGateWaits = 0;
    /// Count rows the JIT applied inline on the frame instead of through its helper: the fast
    /// path that reads a positive count, adds or subtracts one and writes it back. A row that
    /// met a shared or zero count, or a foreign value, goes through the helper and is not counted
    /// here.
    std::uint64_t jitInlineRc = 0;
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
        sum.grainAsked += counts->grainAsked;
        sum.grainTaken += counts->grainTaken;
        sum.grainInPlace += counts->grainInPlace;
        sum.grainForced += counts->grainForced;
        sum.eachAsked += counts->eachAsked;
        sum.eachTaken += counts->eachTaken;
        sum.eachSplit += counts->eachSplit;
        sum.joinWaitNs += counts->joinWaitNs;
        sum.taskGraphs += counts->taskGraphs;
        sum.busyNs += counts->busyNs;
        sum.frameTake += counts->frameTake;
        sum.frameGive += counts->frameGive;
        sum.frameListEmpty += counts->frameListEmpty;
        sum.frameListOver += counts->frameListOver;
        sum.gcGateWaits += counts->gcGateWaits;
        sum.jitInlineRc += counts->jitInlineRc;
    }
    return sum;
}

/// Every thread's own record, copied in registration order: a reading that wants one row per thread
/// rather than the sum, so that a run can show which threads worked and which waited.
inline std::vector<ThreadCounts> rows() {
    std::lock_guard lock(detail::registry().mutex);
    std::vector<ThreadCounts> out;
    out.reserve(detail::registry().threads.size());
    for (const ThreadCounts *counts : detail::registry().threads) {
        out.push_back(*counts);
    }
    return out;
}

/// The difference between two totals, for a run that wants only what it did itself: a process that
/// runs several programs in a row (a plan run) keeps one registry, and each run subtracts the
/// reading it started from.
inline ThreadCounts since(const ThreadCounts &before, const ThreadCounts &now) {
    ThreadCounts delta;
    delta.execPlanOf        = now.execPlanOf - before.execPlanOf;
    delta.execPlanCacheHits = now.execPlanCacheHits - before.execPlanCacheHits;
    delta.planOwnerSwitches = now.planOwnerSwitches - before.planOwnerSwitches;
    delta.grainAsked        = now.grainAsked - before.grainAsked;
    delta.grainTaken        = now.grainTaken - before.grainTaken;
    delta.grainInPlace      = now.grainInPlace - before.grainInPlace;
    delta.grainForced       = now.grainForced - before.grainForced;
    delta.eachAsked         = now.eachAsked - before.eachAsked;
    delta.eachTaken         = now.eachTaken - before.eachTaken;
    delta.eachSplit         = now.eachSplit - before.eachSplit;
    delta.joinWaitNs        = now.joinWaitNs - before.joinWaitNs;
    delta.taskGraphs        = now.taskGraphs - before.taskGraphs;
    delta.busyNs            = now.busyNs - before.busyNs;
    delta.frameTake         = now.frameTake - before.frameTake;
    delta.frameGive         = now.frameGive - before.frameGive;
    delta.frameListEmpty    = now.frameListEmpty - before.frameListEmpty;
    delta.frameListOver     = now.frameListOver - before.frameListOver;
    delta.gcGateWaits       = now.gcGateWaits - before.gcGateWaits;
    delta.jitInlineRc       = now.jitInlineRc - before.jitInlineRc;
    return delta;
}

/// Times one stretch of a thread's work into its record: the write is one `uint64_t` on the
/// thread's own record. A Release build's `if constexpr` leaves no clock read and no write, and the
/// object an introduction still makes is the empty one the optimizer drops.
///
/// A scope inside another scope counts nothing of its own: the outermost one is the stretch, and
/// the work a nested call does is already inside it. Without that, a scope that runs the very graph
/// its caller waits for would be counted twice.
class BusyScope {
  public:
    BusyScope() {
        if constexpr (kProfile) {
            if (level()++ == 0) {
                start_ = std::chrono::steady_clock::now();
            }
        }
    }
    ~BusyScope() {
        if constexpr (kProfile) {
            if (--level() == 0) {
                thread().busyNs +=
                    static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                   std::chrono::steady_clock::now() - start_)
                                                   .count());
            }
        }
    }
    BusyScope(const BusyScope &)            = delete;
    BusyScope &operator=(const BusyScope &) = delete;

  private:
    static int &level() {
        static thread_local int nesting = 0;
        return nesting;
    }
    std::chrono::steady_clock::time_point start_{};
};

} // namespace camel::profile::counters