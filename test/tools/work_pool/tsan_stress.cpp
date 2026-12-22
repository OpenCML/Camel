// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A one-off driver for the pool's race reading. It is compiled by hand on the build host with
// `-fsanitize=thread` and run there: it is not part of any plan, it is not a `camel-remote` switch,
// and no gate reads it. The same shape serves the fork protocol of the later cards (P4, P5), which
// is why it lives here rather than in a plan.
//
//   g++ -std=c++20 -O1 -g -fsanitize=thread -pthread \
//       -I<repo>/src/stdlib/std/exec/include -I<repo>/src/kernel/include \
//       <repo>/src/stdlib/std/exec/work_pool.cpp tsan_stress.cpp -o /tmp/wp_tsan
//
// Three readings, one line each, and exit 0 only when all of them hold:
//   * a queue takes the oldest token at the top and the newest at the bottom;
//   * a pool of one thread starts no thread and runs the fork on the caller;
//   * 12000 forked tokens on four workers, taken by whoever gets there first, each runs once --
//     the shape TSan reads.

#include "camel/execute/work_pool.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

using camel::execute::WorkDeque;
using camel::execute::WorkPool;
using camel::execute::WorkPoolStats;
using camel::execute::WorkToken;

int failures = 0;

void check(bool condition, const char *what) {
    std::printf("%s %s\n", condition ? "ok  " : "FAIL", what);
    if (!condition) {
        ++failures;
    }
}

WorkToken mark(std::uintptr_t value) {
    WorkToken token;
    token.payload = reinterpret_cast<void *>(value);
    return token;
}

std::uintptr_t valueOf(const WorkToken &token) {
    return reinterpret_cast<std::uintptr_t>(token.payload);
}

/// The queue's order: stolen tokens come off the top, oldest first; popped tokens come off the
/// bottom, newest first.
void queueOrder() {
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
                    fromBottom == std::vector<std::uintptr_t>{5, 4} && queue.empty() &&
                    fromTop.size() == 3 && fromBottom.size() == 2;
    std::printf(
        "queue oldest: top=%llu,%llu,%llu bottom=%llu,%llu %s\n",
        static_cast<unsigned long long>(fromTop[0]),
        static_cast<unsigned long long>(fromTop[1]),
        static_cast<unsigned long long>(fromTop[2]),
        static_cast<unsigned long long>(fromBottom[0]),
        static_cast<unsigned long long>(fromBottom[1]),
        ok ? "ok" : "WRONG ORDER");
    check(ok, "the oldest token is taken at the top and the newest popped at the bottom");
}

/// One thread: no worker is started, and the fork runs where it was written.
void oneThreadStartsNone() {
    WorkPool pool(1);
    std::atomic<int> ran{0};
    WorkPool::JoinGroup group;
    for (int index = 0; index < 3; ++index) {
        pool.fork(group, [&ran] { ran.fetch_add(1, std::memory_order_relaxed); });
    }
    pool.join(group);
    std::printf(
        "one thread: started=%u ran=%d\n", pool.startedThreads(), ran.load(std::memory_order_relaxed));
    check(pool.startedThreads() == 0 && ran.load() == 3, "a pool of one thread starts no thread");
}

/// The stress: 12000 tokens on four workers. Every token counts itself, so a token that ran twice
/// or not at all is a number and not an impression.
void stress() {
    constexpr int kWorkers = 4;
    constexpr int kOuter   = 4000;
    constexpr int kTokens  = 3 * kOuter;
    // The pool asks for participants: the four started worker threads below plus the joiner.
    WorkPool pool(kWorkers + 1);
    std::vector<std::atomic<int>> ran(static_cast<std::size_t>(kTokens));
    for (auto &count : ran) {
        count.store(0, std::memory_order_relaxed);
    }
    std::atomic<int> next{0};
    WorkPool::JoinGroup group;
    for (int index = 0; index < kOuter; ++index) {
        pool.fork(group, [&pool, &group, &ran, &next] {
            ran[static_cast<std::size_t>(next.fetch_add(1, std::memory_order_relaxed))]
                .fetch_add(1, std::memory_order_relaxed);
            // Two children forked from a worker: the push comes from a worker's own queue, and
            // either child may be taken anywhere.
            pool.fork(group, [&ran, &next] {
                ran[static_cast<std::size_t>(next.fetch_add(1, std::memory_order_relaxed))]
                    .fetch_add(1, std::memory_order_relaxed);
            });
            pool.fork(group, [&ran, &next] {
                ran[static_cast<std::size_t>(next.fetch_add(1, std::memory_order_relaxed))]
                    .fetch_add(1, std::memory_order_relaxed);
            });
        });
    }
    pool.join(group);
    int once = 0;
    int wrong = 0;
    for (const auto &count : ran) {
        const int value = count.load(std::memory_order_relaxed);
        if (value == 1) {
            ++once;
        } else {
            ++wrong;
        }
    }
    const WorkPoolStats numbers = pool.stats();
    std::printf(
        "stress: tokens=%d executedOnce=%d wrong=%d forks=%llu stolen=%llu selfPops=%llu workers=%u\n",
        kTokens,
        once,
        wrong,
        static_cast<unsigned long long>(numbers.forks),
        static_cast<unsigned long long>(numbers.stolen),
        static_cast<unsigned long long>(numbers.selfPops),
        pool.startedThreads());
    check(once == kTokens && wrong == 0, "every token of the 12000 ran exactly once");
}

} // namespace

int main() {
    queueOrder();
    oneThreadStartsNone();
    stress();
    if (failures != 0) {
        std::printf("FAILED %d check(s)\n", failures);
        return 1;
    }
    std::printf("all checks held\n");
    return 0;
}