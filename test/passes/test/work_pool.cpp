// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The checks of `work_pool.h`, run from a pass so a plan can read them: the queue's order, a pool
// of one thread starting none, the stress that TSan runs, the two costs, and a pool idling.

#include "camel/passes/test/work_pool.h"

#include "camel/execute/pass/registration.h"
#include "camel/execute/work_pool.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <format>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/resource.h>
#endif

namespace {

using camel::execute::WorkDeque;
using camel::execute::WorkPool;
using camel::execute::WorkPoolStats;
using camel::execute::WorkToken;

using Clock = std::chrono::steady_clock;

std::uint64_t nanosSince(Clock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
}

/// The CPU time the process has used so far, in nanoseconds. The reading of "a pool that is
/// stopped uses no CPU" needs it: nothing else in this pass runs while the pool idles.
std::uint64_t processCpuNanos() {
#ifdef _WIN32
    FILETIME created {}, exited {}, kernel {}, user {};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return 0;
    }
    const auto toNanos = [](const FILETIME &time) {
        ULARGE_INTEGER value;
        value.LowPart  = time.dwLowDateTime;
        value.HighPart = time.dwHighDateTime;
        return static_cast<std::uint64_t>(value.QuadPart) * 100ull; // 100ns ticks
    };
    return toNanos(kernel) + toNanos(user);
#else
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return 0;
    }
    const auto toNanos = [](const timeval &time) {
        return static_cast<std::uint64_t>(time.tv_sec) * 1000000000ull +
               static_cast<std::uint64_t>(time.tv_usec) * 1000ull;
    };
    return toNanos(usage.ru_utime) + toNanos(usage.ru_stime);
#endif
}

WorkToken mark(std::uintptr_t value) {
    WorkToken token;
    token.payload = reinterpret_cast<void *>(value);
    return token;
}

std::uintptr_t valueOf(const WorkToken &token) {
    return reinterpret_cast<std::uintptr_t>(token.payload);
}

std::string joined(const std::vector<std::uintptr_t> &values) {
    std::string text;
    for (const std::uintptr_t value : values) {
        if (!text.empty()) {
            text += ",";
        }
        text += std::to_string(value);
    }
    return text;
}

} // namespace

const camel::runtime::Program *
WorkPoolTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // 1. The queue: a thief takes the top, which is the oldest token; the owner pops the bottom,
    //    which is the newest.
    {
        WorkDeque queue;
        for (std::uintptr_t value = 1; value <= 5; ++value) {
            queue.push(mark(value));
        }
        std::vector<std::uintptr_t> fromTop, fromBottom;
        WorkToken token;
        if (queue.steal(token)) {
            fromTop.push_back(valueOf(token));
        }
        if (queue.steal(token)) {
            fromTop.push_back(valueOf(token));
        }
        if (queue.pop(token)) {
            fromBottom.push_back(valueOf(token));
        }
        if (queue.steal(token)) {
            fromTop.push_back(valueOf(token));
        }
        if (queue.pop(token)) {
            fromBottom.push_back(valueOf(token));
        }
        const bool ok = fromTop == std::vector<std::uintptr_t>{1, 2, 3} &&
                        fromBottom == std::vector<std::uintptr_t>{5, 4} && queue.empty();
        os << std::format(
            "WORKPOOL oldest ok={} top={} bottom={}\n",
            ok ? "yes" : "no",
            joined(fromTop),
            joined(fromBottom));
    }

    // 2. A pool of one thread starts no thread, and the fork is the call.
    {
        WorkPool pool(1);
        std::atomic<int> ran{0};
        WorkPool::JoinGroup group;
        for (int index = 0; index < 3; ++index) {
            pool.fork(group, [&ran] { ran.fetch_add(1, std::memory_order_relaxed); });
        }
        pool.join(group);
        os << std::format(
            "WORKPOOL p1 threads={} ran={}\n",
            pool.startedThreads(),
            ran.load(std::memory_order_relaxed));
    }

    // 3. The stress: every token runs exactly once while several workers take each other's, which
    //    is what TSan reads. A task forks two children of its own, so a worker pushes to its own
    //    queue and its children may be taken anywhere.
    {
        WorkPool pool(4);
        constexpr int kOuter = 4000;
        std::atomic<long long> ran{0};
        std::atomic<long long> sum{0};
        WorkPool::JoinGroup group;
        for (int index = 0; index < kOuter; ++index) {
            pool.fork(group, [&pool, &ran, &sum, &group, index] {
                ran.fetch_add(1, std::memory_order_relaxed);
                sum.fetch_add(index, std::memory_order_relaxed);
                pool.fork(group, [&ran, &sum, index] {
                    ran.fetch_add(1, std::memory_order_relaxed);
                    sum.fetch_add(2 * index, std::memory_order_relaxed);
                });
                pool.fork(group, [&ran, &sum, index] {
                    ran.fetch_add(1, std::memory_order_relaxed);
                    sum.fetch_add(3 * index, std::memory_order_relaxed);
                });
            });
        }
        pool.join(group);
        pool.waitForIdle();
        const long long expectedRan = 3ll * kOuter;
        const long long expectedSum = 6ll * kOuter * (kOuter - 1) / 2;
        const bool ok = ran.load() == expectedRan && sum.load() == expectedSum;
        os << std::format(
            "WORKPOOL stress ok={} ran={} sum={} expected={} expectedSum={}\n",
            ok ? "yes" : "no",
            ran.load(),
            sum.load(),
            expectedRan,
            expectedSum);
        const WorkPoolStats numbers = pool.stats();
        os << std::format(
            "WORKPOOL bench takeToStartNs={} forks={} stolen={} selfPops={}\n",
            numbers.forks == 0 ? 0 : numbers.takeToStartNs / numbers.forks,
            numbers.forks,
            numbers.stolen,
            numbers.selfPops);
    }

    // 4. The queue's own cost: one push and one pop of the same deque, and the same number of
    //    empty loop turns for the ratio the schedule asks for.
    {
        WorkDeque queue;
        constexpr int kRounds = 2000000;
        const WorkToken token = mark(7);
        WorkToken taken;
        auto start            = Clock::now();
        for (int index = 0; index < kRounds; ++index) {
            queue.push(token);
            queue.pop(taken);
        }
        const std::uint64_t pushPopNs = nanosSince(start) / kRounds;
        start                        = Clock::now();
        std::uintptr_t sink          = 0;
        for (int index = 0; index < kRounds; ++index) {
            sink += static_cast<std::uintptr_t>(index) & 7u;
        }
        const std::uint64_t emptyLoopNs = nanosSince(start) / kRounds;
        // A zero here is not a small ratio: it is the empty loop falling below what the clock
        // resolves per round, and a number would be read as "pushing and popping is nearly free".
        const std::string ratio =
            emptyLoopNs == 0 ? std::string("n/a")
                             : std::format("{}", pushPopNs / emptyLoopNs);
        os << std::format(
            "WORKPOOL bench pushPopNs={} emptyLoopNs={} ratio={} sink={}\n",
            pushPopNs,
            emptyLoopNs,
            ratio,
            sink);
        if (emptyLoopNs == 0) {
            os << "WORKPOOL bench the empty loop is below the clock's resolution per round, so "
                  "there is no ratio to report\n";
        }
    }

    // 5. A pool idling: sixteen threads stopped for one second use no CPU (the reading the
    //    schedule's `-t16` asks for). The process CPU delta is the whole process, and nothing
    //    else here runs in the window.
    {
        constexpr unsigned kThreads = 16;
        WorkPool pool(kThreads);
        const std::uint64_t before = processCpuNanos();
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const std::uint64_t after = processCpuNanos();
        os << std::format(
            "WORKPOOL idle threads={} cpuMs={} cpuNs={}\n",
            pool.startedThreads(),
            (after - before) / 1000000ull,
            after - before);
    }

    return program;
}

CAMEL_PASS_KERNEL(
    workPoolKernel, kWorkPoolTestPass, camel::execute::makePass<WorkPoolTestPass>());