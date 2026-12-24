// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The checks of `work_pool.h`, run from a pass so a plan can read them: the queue's order, a pool
// of one thread starting none, the stress that TSan runs, the two costs, and a pool idling.

#include "camel/passes/test/work_pool.h"

#include "camel/execute/pass/registration.h"
#include "camel/execute/work_pool.h"

#include <algorithm>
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

/// A token that counts its run in a shared counter, for a group of low-level tokens.
struct GroupCounter {
    std::atomic<int> ran{0};

    static void run(void *raw) {
        static_cast<GroupCounter *>(raw)->ran.fetch_add(1, std::memory_order_relaxed);
    }

    WorkToken token() {
        WorkToken out;
        out.payload = this;
        out.run     = &GroupCounter::run;
        return out;
    }
};

/// Tokens that have to run together: each waits until every party has started. The deadline
/// turns a pool that cannot run them together into a failed check instead of a hang.
struct GroupBarrier {
    std::atomic<int> started{0};
    std::atomic<int> finished{0};
    int parties = 0;

    static void run(void *raw) {
        GroupBarrier *barrier = static_cast<GroupBarrier *>(raw);
        barrier->started.fetch_add(1, std::memory_order_acq_rel);
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (barrier->started.load(std::memory_order_acquire) < barrier->parties &&
               Clock::now() < deadline) {
            std::this_thread::yield();
        }
        if (barrier->started.load(std::memory_order_acquire) >= barrier->parties) {
            barrier->finished.fetch_add(1, std::memory_order_release);
        }
    }

    WorkToken token() {
        WorkToken out;
        out.payload = this;
        out.run     = &GroupBarrier::run;
        return out;
    }
};

/// A token that pushes its children into the same group while it runs, so the group's count is
/// raised after its root was pushed and before that root finishes.
struct GroupTree {
    WorkPool *pool             = nullptr;
    WorkPool::JoinGroup *group = nullptr;
    std::atomic<int> *ran      = nullptr;
    GroupTree *nodes           = nullptr;
    int firstChild             = 0;
    int childCount             = 0;

    static void run(void *raw) {
        GroupTree *node = static_cast<GroupTree *>(raw);
        node->ran->fetch_add(1, std::memory_order_relaxed);
        for (int index = 0; index < node->childCount; ++index) {
            WorkToken token;
            token.payload = &node->nodes[node->firstChild + index];
            token.run     = &GroupTree::run;
            node->pool->push(token, *node->group);
        }
    }
};

/// A token that counts its run, for the wakeup race where only "the probe ran" matters.
struct RanToken {
    std::atomic<int> ran{0};

    static void run(void *raw) {
        static_cast<RanToken *>(raw)->ran.fetch_add(1, std::memory_order_release);
    }

    WorkToken token() {
        WorkToken out;
        out.payload = this;
        out.run     = &RanToken::run;
        return out;
    }
};

bool waitForCount(const std::atomic<int> &value, int target, std::chrono::microseconds limit) {
    const auto deadline = Clock::now() + limit;
    while (value.load(std::memory_order_acquire) < target) {
        if (Clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

void spinFor(std::chrono::microseconds span) {
    const auto until = Clock::now() + span;
    while (Clock::now() < until) {
        std::this_thread::yield();
    }
}

/// Tokens that stay running until released, so a join can wait on a group whose work is in hand.
struct GroupGate {
    std::atomic<int> started{0};
    std::atomic<int> finished{0};
    std::atomic<bool> release{false};
    std::atomic<bool> timedOut{false};

    static void run(void *raw) {
        GroupGate *gate = static_cast<GroupGate *>(raw);
        gate->started.fetch_add(1, std::memory_order_acq_rel);
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (!gate->release.load(std::memory_order_acquire)) {
            if (Clock::now() >= deadline) {
                gate->timedOut.store(true, std::memory_order_release);
                break;
            }
            std::this_thread::yield();
        }
        gate->finished.fetch_add(1, std::memory_order_release);
    }

    WorkToken token() {
        WorkToken out;
        out.payload = this;
        out.run     = &GroupGate::run;
        return out;
    }
};

} // namespace

const Function *WorkPoolTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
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

    // 3. A group of low-level tokens: pushing a token into the group raises its count, and the
    //    token lowers it when it finishes. A fork in the same group shares that count.
    {
        WorkPool pool(4);
        WorkPool::JoinGroup group;
        GroupCounter counter;
        constexpr int kTokens = 256;
        for (int index = 0; index < kTokens; ++index) {
            pool.push(counter.token(), group);
        }
        pool.fork(group, [&counter] { counter.ran.fetch_add(1, std::memory_order_relaxed); });
        pool.join(group);
        const int ran = counter.ran.load(std::memory_order_relaxed);
        os << std::format(
            "WORKPOOL group ok={} tokens={} forked=1 ran={}\n",
            ran == kTokens + 1 ? "yes" : "no",
            kTokens,
            ran);
    }

    // 4. The same group on one thread: the joining caller runs the tokens, and the group is
    //    complete before join returns.
    {
        WorkPool pool(1);
        WorkPool::JoinGroup group;
        GroupCounter counter;
        constexpr int kTokens = 8;
        for (int index = 0; index < kTokens; ++index) {
            pool.push(counter.token(), group);
        }
        pool.join(group);
        const int ran = counter.ran.load(std::memory_order_relaxed);
        os << std::format(
            "WORKPOOL group-p1 threads={} ok={} ran={}\n",
            pool.startedThreads(),
            ran == kTokens ? "yes" : "no",
            ran);
    }

    // 5. A group whose tokens wait for one another: every token has to be running at once for the
    //    group to finish.
    {
        WorkPool pool(4);
        WorkPool::JoinGroup group;
        GroupBarrier barrier;
        barrier.parties = 3;
        for (int index = 0; index < barrier.parties; ++index) {
            pool.push(barrier.token(), group);
        }
        pool.join(group);
        const int started  = barrier.started.load(std::memory_order_relaxed);
        const int finished = barrier.finished.load(std::memory_order_relaxed);
        os << std::format(
            "WORKPOOL group-barrier ok={} started={} finished={}\n",
            started == barrier.parties && finished == barrier.parties ? "yes" : "no",
            started,
            finished);
    }

    // 6. A tree of tokens in one group: every token pushes its children into the group before it
    //    finishes, so the group's count keeps rising while the join is already waiting. A round
    //    that loses a count either ends with a short count or never ends.
    {
        WorkPool pool(4);
        constexpr int kNodes  = 15;
        constexpr int kRounds = 64;
        bool ok               = true;
        int totalRan          = 0;
        for (int round = 0; round < kRounds; ++round) {
            WorkPool::JoinGroup group;
            std::atomic<int> ran{0};
            std::vector<GroupTree> nodes(kNodes);
            for (int index = 0; index < kNodes; ++index) {
                nodes[index].pool       = &pool;
                nodes[index].group      = &group;
                nodes[index].ran        = &ran;
                nodes[index].nodes      = nodes.data();
                nodes[index].firstChild = 2 * index + 1;
                const int remaining     = kNodes - nodes[index].firstChild;
                nodes[index].childCount = remaining <= 0 ? 0 : (remaining >= 2 ? 2 : 1);
            }
            WorkToken root;
            root.payload = &nodes[0];
            root.run     = &GroupTree::run;
            pool.push(root, group);
            pool.join(group);
            const int got = ran.load(std::memory_order_relaxed);
            totalRan += got;
            ok = ok && got == kNodes;
        }
        os << std::format(
            "WORKPOOL group-tree ok={} rounds={} ran={} expected={}\n",
            ok ? "yes" : "no",
            kRounds,
            totalRan,
            kRounds * kNodes);
    }

    // 7. A group that is running when the join starts: the join waits for its running tokens and
    //    wakes when the last one finishes.
    {
        WorkPool pool(4);
        WorkPool::JoinGroup group;
        GroupGate gate;
        constexpr int kSegments = 3;
        for (int index = 0; index < kSegments; ++index) {
            pool.push(gate.token(), group);
        }
        std::thread releaser([&gate] {
            const auto deadline = Clock::now() + std::chrono::seconds(5);
            while (gate.started.load(std::memory_order_acquire) < kSegments &&
                   Clock::now() < deadline) {
                std::this_thread::yield();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            gate.release.store(true, std::memory_order_release);
        });
        const auto start = Clock::now();
        pool.join(group);
        const auto waited =
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        const bool early = gate.finished.load(std::memory_order_acquire) < kSegments;
        releaser.join();
        const int finished = gate.finished.load(std::memory_order_acquire);
        const bool ok =
            !early && !gate.timedOut.load(std::memory_order_acquire) && finished == kSegments;
        os << std::format(
            "WORKPOOL group-wake ok={} started={} finished={} waitedMs={}\n",
            ok ? "yes" : "no",
            gate.started.load(std::memory_order_acquire),
            finished,
            waited);
    }

    // 8. The stress: every token runs exactly once while several workers take each other's, which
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

    // 9. The queue's own cost: one push and one pop of the same deque, and the same number of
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
        // The average above is one number; one push+pop's cost has a spread too. Keep each
        // sample of many pairs and read the order statistics, so a report can say where the
        // cost sits and how long its tail is rather than only where the mean sits.
        constexpr int kSamples       = 201;
        constexpr int kSampleRounds  = 8192;
        std::vector<std::uint64_t> sampleNs;
        sampleNs.reserve(kSamples);
        for (int sample = 0; sample < kSamples; ++sample) {
            const auto sampleStart = Clock::now();
            for (int index = 0; index < kSampleRounds; ++index) {
                queue.push(token);
                queue.pop(taken);
            }
            sampleNs.push_back(nanosSince(sampleStart) / kSampleRounds);
        }
        std::sort(sampleNs.begin(), sampleNs.end());
        const auto at = [&sampleNs](int percent) {
            return sampleNs[static_cast<std::size_t>((sampleNs.size() - 1) * percent / 100)];
        };
        os << std::format(
            "WORKPOOL benchSample samples={} rounds={} minNs={} p50Ns={} p90Ns={} p99Ns={} "
            "maxNs={}\n",
            kSamples,
            kSampleRounds,
            sampleNs.front(),
            at(50),
            at(90),
            at(99),
            sampleNs.back());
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

    // 10. A push landing as a worker stops looking must not be slept on. One worker is held
    //     inside a token for the whole run, so exactly one other worker can be parking; that
    //     worker runs a tick token, then walks into its stop while the push of a probe sweeps
    //     across the spin and the park. A probe that has not run by the timeout is a lost
    //     wakeup, counted rather than assumed. The sweep walks one microsecond per attempt in no
    //     fixed order, so it lands in every part of that instant over the run.
    {
        WorkPool pool(3); // two started threads: the held one and the one that parks
        GroupGate hold;
        pool.push(hold.token());
        // A generous wait per token: under TSan a worker can be descheduled for a stretch, and
        // that is not the same as a push that no one ever wakes up to take.
        const bool held = waitForCount(hold.started, 1, std::chrono::milliseconds(1000));
        RanToken tick;
        RanToken probe;
        constexpr int kAttempts    = 800;
        constexpr int kSweepMicros = 300;
        int lost                   = 0;
        int attempts               = 0;
        if (held) {
            for (; attempts < kAttempts; ++attempts) {
                tick.ran.store(0, std::memory_order_relaxed);
                pool.push(tick.token());
                if (!waitForCount(tick.ran, 1, std::chrono::milliseconds(1000))) {
                    ++lost;
                    break;
                }
                const int delay = static_cast<int>(
                    (static_cast<unsigned>(attempts) * 2654435761u) %
                    static_cast<unsigned>(kSweepMicros));
                if (delay > 0) {
                    spinFor(std::chrono::microseconds(delay));
                }
                probe.ran.store(0, std::memory_order_relaxed);
                pool.push(probe.token());
                if (!waitForCount(probe.ran, 1, std::chrono::milliseconds(1000))) {
                    ++lost;
                    break;
                }
            }
        }
        hold.release.store(true, std::memory_order_release);
        os << std::format(
            "WORKPOOL wake-race ok={} held={} attempts={} lost={}\n",
            held && lost == 0 ? "yes" : "no",
            held ? "yes" : "no",
            attempts,
            lost);
    }

    // 11. A pool idling: sixteen participants (fifteen started threads plus the caller) stopped
    //     for one second use no CPU (the reading the schedule's `-t16` asks for). The process
    //     CPU delta is the whole process, and nothing else here runs in the window.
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

    return passResultFunction(program);
}

CAMEL_PASS_KERNEL(
    workPoolKernel, kWorkPoolTestPass, camel::execute::makePass<WorkPoolTestPass>());