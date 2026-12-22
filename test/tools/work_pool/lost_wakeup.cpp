// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A driver for the pool's lost-wakeup reading, compiled by hand on the build host:
//
//   g++ -std=c++20 -O2 -pthread -I<repo>/src/stdlib/std/exec/include -I<repo>/src/kernel/include \
//       <repo>/src/stdlib/std/exec/work_pool.cpp lost_wakeup.cpp -o /tmp/wp_lost_wakeup
//
//   /tmp/wp_lost_wakeup [workers] [attempts] [sweep-microseconds] [timeout-milliseconds]
//
// The reading is about the instant a worker stops looking: it has found nothing, registers itself
// parked in the bitmap, and scans every queue one last time before it waits on its own atomic
// word. A push that lands before that scan finds the token there; a push that lands after it sees
// the parked bit and wakes the thread. A push that lands in between must not slip past both: the
// driver puts a push into that instant and asks whether the token ran.
//
// One worker is parked inside a token for the whole run, so exactly one worker can ever be waiting:
// the reading is about one thread's instant, and a second waiting worker would be woken by the
// push and hide it. An attempt then pushes one token (the free worker takes it and looks again),
// waits out a share of the spin that follows, and pushes one more; a token that has not run by the
// timeout is a lost wakeup. The delay walks the sweep from attempt to attempt, so that the walk
// lands in the instant whichever way the machine's spin falls.
//
// Exit 0 when nothing was lost, 1 when at least one was -- that is the whole judgement.

#include "camel/execute/work_pool.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

using camel::execute::WorkPool;
using camel::execute::WorkToken;

using Clock = std::chrono::steady_clock;

/// A token that says it ran. One that never runs leaves zero: a count, not an impression.
struct Token {
    std::atomic<int> ran{0};

    static void run(void *raw) { static_cast<Token *>(raw)->ran.fetch_add(1, std::memory_order_release); }

    WorkToken token() {
        WorkToken out;
        out.payload = this;
        out.run     = &Token::run;
        return out;
    }
};

/// The token that keeps one worker out of the way: it starts, says so, and stays until released.
struct Park {
    std::atomic<bool> started{false};
    std::atomic<bool> released{false};

    static void run(void *raw) {
        Park *park = static_cast<Park *>(raw);
        park->started.store(true, std::memory_order_release);
        while (!park->released.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
    }

    WorkToken token() {
        WorkToken out;
        out.payload = this;
        out.run     = &Park::run;
        return out;
    }
};

/// Wait for a count to reach its target, giving up at the deadline. Answers whether it did.
bool waitFor(const std::atomic<int> &value, int target, std::chrono::microseconds limit) {
    const auto deadline = Clock::now() + limit;
    while (value.load(std::memory_order_acquire) < target) {
        if (Clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

bool waitForFlag(const std::atomic<bool> &value, std::chrono::microseconds limit) {
    const auto deadline = Clock::now() + limit;
    while (!value.load(std::memory_order_acquire)) {
        if (Clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

void busyWait(std::chrono::microseconds span) {
    const auto until = Clock::now() + span;
    while (Clock::now() < until) {
        std::this_thread::yield();
    }
}

} // namespace

int main(int argc, char **argv) {
    const unsigned workers = argc > 1 ? static_cast<unsigned>(std::strtoul(argv[1], nullptr, 10)) : 2u;
    const int attempts     = argc > 2 ? std::atoi(argv[2]) : 20000;
    const int sweepMicros  = argc > 3 ? std::atoi(argv[3]) : 300;
    // Wide enough that a worker descheduled under TSan is not read as a token that no one
    // ever woke for; a genuinely lost wakeup does not run no matter how long the wait.
    const int timeoutMs    = argc > 4 ? std::atoi(argv[4]) : 1000;
    if (workers < 2 || attempts < 1 || sweepMicros < 1 || timeoutMs < 1) {
        std::fprintf(
            stderr,
            "usage: %s [workers(>=2)] [attempts] [sweep-us] [timeout-ms]\n",
            argv[0]);
        return 2;
    }

    // `workers` is how many threads to start; the pool asks for participants and starts one
    // fewer than that, so asking for workers + 1 starts `workers` and leaves the caller out.
    WorkPool pool(workers + 1);
    Park park;
    Token tick;
    Token probe;
    bool parked = false;
    int lost    = 0;
    int attempt = 0;
    for (; attempt < attempts; ++attempt) {
        if (!parked) {
            // Park one worker, and give the pool a moment to settle into one free worker.
            pool.push(park.token());
            if (!waitForFlag(park.started, std::chrono::milliseconds(200))) {
                std::printf("the parked token did not start\n");
                lost = -1;
                break;
            }
            busyWait(std::chrono::microseconds(1000));
            parked = true;
        }
        // The tick: the free worker takes it, so it is looking again -- and then it spins and stops.
        tick.ran.store(0, std::memory_order_relaxed);
        pool.push(tick.token());
        if (!waitFor(tick.ran, 1, std::chrono::microseconds(200000))) {
            std::printf("the tick token did not run on attempt %d\n", attempt);
            lost = -1;
            break;
        }
        // Sweep the spin: one microsecond per attempt, walking the sweep in no fixed order, so the
        // push lands in every part of the spin -- and in the instant after it -- over the run.
        const int delay = static_cast<int>(
            (static_cast<unsigned>(attempt) * 2654435761u) % static_cast<unsigned>(sweepMicros));
        if (delay > 0) {
            busyWait(std::chrono::microseconds(delay));
        }
        probe.ran.store(0, std::memory_order_relaxed);
        pool.push(probe.token());
        if (!waitFor(probe.ran, 1, std::chrono::milliseconds(timeoutMs))) {
            ++lost;
            break;
        }
    }

    if (parked) {
        park.released.store(true, std::memory_order_release);
    }
    pool.stop();
    std::printf(
        "lost_wakeup: workers=%u attempts=%d sweepUs=%d timeoutMs=%d lost=%d\n",
        workers,
        attempt + (lost > 0 ? 1 : 0),
        sweepMicros,
        timeoutMs,
        lost);
    if (lost != 0) {
        std::printf("lost wakeup: a token pushed as the worker stopped looking was not taken\n");
        return 1;
    }
    std::printf("no lost wakeup in %d attempt(s)\n", attempt);
    return 0;
}