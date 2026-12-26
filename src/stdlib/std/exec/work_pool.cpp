// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/work_pool.h"

#include "camel/execute/limits.h"
#include "camel/profile/build_mode.h"
#include "camel/utils/big_stack_thread.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <thread>
#include <utility>

#if defined(_MSC_VER) || defined(__i386__) || defined(__x86_64__)
#include <immintrin.h>
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(CLOCK_THREAD_CPUTIME_ID)
#include <time.h>
#endif

namespace camel::execute {
namespace {

using Clock = std::chrono::steady_clock;

/// The thread and the worker it runs as: what a worker needs to know about itself without asking
/// the pool.
thread_local WorkPool *tl_pool  = nullptr;
thread_local unsigned tl_worker = WorkPool::kNotAWorker;

/// A pause that keeps the core spinning, as a spin before blocking should: `pause` on x86, a yield
/// elsewhere, which is the platform's own answer to "wait a moment without blocking".
inline void relaxCpu() noexcept {
#if defined(_MSC_VER) || defined(__i386__) || defined(__x86_64__)
    _mm_pause();
#else
    std::this_thread::yield();
#endif
}

std::uint64_t sinceNanos(Clock::time_point start) noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
}

/// The steady clock's reading as a number, for the one word that carries a participant's current
/// activity beside the instant it began.
std::uint64_t steadyNanos() noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch())
            .count());
}

/// What a participant is doing, in the low two bits of its activity word; the rest of the word is
/// the steady-clock nanosecond the activity began. Zero is "not in the pool": a slot whose thread
/// has not entered yet, or one that has left.
constexpr unsigned kActivityGone = 0;
constexpr unsigned kActivityOwn  = 1;
constexpr unsigned kActivityHelp = 2;
constexpr unsigned kActivityStop = 3;

constexpr std::uint64_t kActivityMask = 3;

/// How long a worker spins before it blocks. A token is usually pushed and taken in the same
/// instant; a hundred-odd pauses cover that without making fifteen idle threads burn a
/// measurable amount of CPU while they wait.
constexpr unsigned kSpinRounds = 128;

/// True once the calling thread has used a quarter of its native stack. Helping at a join runs
/// another chain on this stack; when the stack is this full, wait for the others instead of
/// stacking a second activation on it (the scheduler's native-stack rule, 1.6).
bool nativeStackIsTightForHelp() {
    uintptr_t low  = 0;
    uintptr_t high = 0;
    camel::execute::nativeStackBounds(low, high);
    if (low == 0) {
        return false; // stack bounds are not read on this platform: no guard
    }
    volatile char marker = 0;
    const uintptr_t here = reinterpret_cast<uintptr_t>(&marker);
    if (here <= low || here > high) {
        return false;
    }
    return (high - here) > (high - low) / 4;
}

} // namespace

std::uint64_t threadCpuNanos() noexcept {
#if defined(_WIN32)
    FILETIME created{}, exited{}, kernel{}, user{};
    if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user) == 0) {
        return 0;
    }
    // FILETIME counts 100-nanosecond ticks, in two 32-bit halves.
    const auto ticks = [](const FILETIME &time) -> std::uint64_t {
        const std::uint64_t value = (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) |
                                    static_cast<std::uint64_t>(time.dwLowDateTime);
        return value * 100ull;
    };
    return ticks(kernel) + ticks(user);
#elif defined(CLOCK_THREAD_CPUTIME_ID)
    struct timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ull +
           static_cast<std::uint64_t>(ts.tv_nsec);
#else
    return 0;
#endif
}

// ---------------------------------------------------------------------------------------------
// WorkDeque
// ---------------------------------------------------------------------------------------------

void WorkDeque::push(const WorkToken &token) {
    const std::size_t bottom = bottom_.load(std::memory_order_relaxed);
    const std::size_t top    = top_.load(std::memory_order_acquire);
    if (bottom - top >= kCapacity) {
        pushOverflow(token);
        return;
    }
    Slot &slot = slots_[bottom & kMask];
    // The pointer is the last word written, with release: a thief that reads it also has the
    // function and the group, and the order is the fence the algorithm needs.
    slot.run   = token.run;
    slot.group = token.group;
    slot.payload.store(token.payload, std::memory_order_release);
    bottom_.store(bottom + 1, std::memory_order_release);
}

bool WorkDeque::pop(WorkToken &out) {
    std::size_t bottom = bottom_.load(std::memory_order_relaxed);
    std::size_t top    = top_.load(std::memory_order_relaxed);
    if (bottom == 0 || bottom <= top) {
        return popOverflow(out);
    }
    if (bottom - top == 1) {
        // One token left. It is the race with a thief, and the top CAS decides it; the owner needs
        // neither a bottom store nor the full fence the general path takes, because there is no
        // second token a thief could take while the owner's bottom store is still in flight. The
        // CAS also leaves the ring empty with bottom unchanged (top catches up to it).
        if (!top_.compare_exchange_strong(
                top,
                top + 1,
                std::memory_order_seq_cst,
                std::memory_order_relaxed)) {
            return popOverflow(out);
        }
        Slot &slot  = slots_[top & kMask];
        out.payload = slot.payload.load(std::memory_order_acquire);
        out.run     = slot.run;
        out.group   = slot.group;
        return true;
    }
    bottom -= 1;
    bottom_.store(bottom, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    top = top_.load(std::memory_order_relaxed);
    if (top <= bottom) {
        if (top == bottom) {
            // One token left: the owner and a thief race for it, and the CAS decides.
            if (!top_.compare_exchange_strong(
                    top,
                    top + 1,
                    std::memory_order_seq_cst,
                    std::memory_order_relaxed)) {
                // A thief took the last token: the top is now one past the index the owner took,
                // and the bottom goes back to where the token was, so the two readings agree that
                // the ring is empty. Restoring anything other than that leaves a slot the ring
                // does not hold -- which a thief would then take as if it were a token.
                bottom_.store(bottom + 1, std::memory_order_relaxed);
                return popOverflow(out);
            }
            bottom_.store(bottom + 1, std::memory_order_relaxed);
        }
        Slot &slot  = slots_[bottom & kMask];
        out.payload = slot.payload.load(std::memory_order_acquire);
        out.run     = slot.run;
        out.group   = slot.group;
        return true;
    }
    // A thief took the last token between the two readings: put the bottom back where the top is.
    bottom_.store(top, std::memory_order_relaxed);
    return popOverflow(out);
}

bool WorkDeque::popIf(void *payload, WorkToken &out) {
    std::size_t bottom = bottom_.load(std::memory_order_relaxed);
    std::size_t top    = top_.load(std::memory_order_relaxed);
    if (bottom == 0 || bottom <= top) {
        if (overflowCount_.load(std::memory_order_acquire) == 0) {
            return false;
        }
        std::lock_guard<std::mutex> lock(overflowMutex_);
        if (overflow_.empty() || overflow_.back().payload != payload) {
            return false;
        }
        out = overflow_.back();
        overflow_.pop_back();
        overflowCount_.fetch_sub(1, std::memory_order_release);
        return true;
    }
    Slot &newest = slots_[(bottom - 1) & kMask];
    if (newest.payload.load(std::memory_order_acquire) != payload) {
        return false;
    }
    bottom -= 1;
    bottom_.store(bottom, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    top = top_.load(std::memory_order_relaxed);
    if (top > bottom) {
        // A thief took the token while this owner was reaching for it.
        bottom_.store(top, std::memory_order_relaxed);
        return false;
    }
    if (top == bottom) {
        // One token left: the owner and a thief race for it, and the CAS decides.
        if (!top_.compare_exchange_strong(
                top,
                top + 1,
                std::memory_order_seq_cst,
                std::memory_order_relaxed)) {
            bottom_.store(bottom + 1, std::memory_order_relaxed);
            return false;
        }
        bottom_.store(bottom + 1, std::memory_order_relaxed);
    }
    Slot &slot  = slots_[bottom & kMask];
    out.payload = slot.payload.load(std::memory_order_acquire);
    out.run     = slot.run;
    out.group   = slot.group;
    return out.payload == payload;
}

bool WorkDeque::steal(WorkToken &out) {
    std::size_t top = top_.load(std::memory_order_acquire);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const std::size_t bottom = bottom_.load(std::memory_order_acquire);
    if (top >= bottom) {
        // Nothing in the ring: the oldest token is the front of the overflow, if any.
        if (overflowCount_.load(std::memory_order_acquire) == 0) {
            return false;
        }
        std::lock_guard<std::mutex> lock(overflowMutex_);
        if (overflow_.empty()) {
            return false;
        }
        out = overflow_.front();
        overflow_.erase(overflow_.begin());
        overflowCount_.fetch_sub(1, std::memory_order_release);
        return true;
    }
    Slot &slot          = slots_[top & kMask];
    const void *payload = slot.payload.load(std::memory_order_acquire);
    void (*run)(void *) = slot.run;
    void *group         = slot.group;
    // The read comes first and is thrown away if the claim fails: the owner may have taken the
    // same token, and then there is nothing to report.
    if (!top_.compare_exchange_strong(
            top,
            top + 1,
            std::memory_order_seq_cst,
            std::memory_order_relaxed)) {
        return false;
    }
    out.payload = const_cast<void *>(payload);
    out.run     = run;
    out.group   = group;
    return true;
}

bool WorkDeque::empty() const { return size() == 0; }

std::size_t WorkDeque::size() const {
    const std::size_t bottom = bottom_.load(std::memory_order_acquire);
    const std::size_t top    = top_.load(std::memory_order_acquire);
    const std::size_t overflow = overflowCount_.load(std::memory_order_acquire);
    return (bottom > top ? bottom - top : 0) + overflow;
}

void WorkDeque::pushOverflow(const WorkToken &token) {
    std::lock_guard<std::mutex> lock(overflowMutex_);
    overflow_.push_back(token);
    overflowCount_.fetch_add(1, std::memory_order_release);
}

bool WorkDeque::popOverflow(WorkToken &out) {
    if (overflowCount_.load(std::memory_order_acquire) == 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(overflowMutex_);
    if (overflow_.empty()) {
        return false;
    }
    out = overflow_.back();
    overflow_.pop_back();
    overflowCount_.fetch_sub(1, std::memory_order_release);
    return true;
}

// ---------------------------------------------------------------------------------------------
// WorkPool
// ---------------------------------------------------------------------------------------------

struct WorkPool::Task {
    std::function<void()> body;
    JoinGroup *group = nullptr;
};

struct alignas(64) WorkPool::Worker {
    WorkPool *pool = nullptr;
    unsigned id    = 0;
    /// This participant's own parking spot: 1 means parked, 0 awake/wake requested. The worker
    /// sets it before its bit in `parked_`; a waker clears the bit, then writes 0 and notifies
    /// through wakeThread (that write is seq_cst; the reason is there).
    std::atomic<std::uint32_t> wake{0};
    /// The participant that last took one of this worker's tokens: the queue a join looks at first.
    std::atomic<unsigned> lastThief{WorkPool::kNotAWorker};
    std::atomic<std::uint64_t> claimedAtNanos{0};
    std::atomic<std::uint64_t> ownNanos{0};
    std::atomic<std::uint64_t> helpNanos{0};
    std::atomic<std::uint64_t> idleNanos{0};
    /// The participant's thread CPU time since it entered the pool (profile build only).
    std::atomic<std::uint64_t> cpuNanos{0};
    /// What the participant is doing now and since when: the low two bits are one of the activity
    /// values, the rest is the steady-clock nanosecond that activity began; zero is "not in the
    /// pool". Written by the participant only, read by whoever takes the reading.
    std::atomic<std::uint64_t> activityWord{0};
    /// The last activity written to `activityWord`, as the participant's own thread knows it.
    unsigned activity = kActivityGone;
    /// The participant's thread CPU clock when it entered the pool (its own thread only).
    std::uint64_t cpuBaseNs = 0;
    /// This participant's counts. Kept on its own cache line, away from other participants'.
    Counters counters;
};

struct WorkPool::Thread {
    camel::utils::BigStackThread thread;

    explicit Thread(std::function<void()> body)
        : thread(camel::utils::BigStackThread::stackBytes(), std::move(body)) {}
};

WorkPool *currentWorkPool() noexcept { return tl_pool; }

unsigned WorkPool::hardwareThreads() noexcept {
    const unsigned cores = std::thread::hardware_concurrency();
    return cores == 0 ? 1u : cores;
}

WorkPool::WorkPool(unsigned threads) : threads_(threads == 0 ? 1u : threads) {
    openedAtNs_ = steadyNanos();
    // A pool of P participants starts P - 1 threads; the caller takes the last slot, either
    // through attachCurrentThread() or, if it has not, at its first join. Every slot has a queue
    // and a row of counters, so the caller is not a special case in the data.
    const unsigned slots = threads_;
    parkedWords_         = (slots + 63u) / 64u;
    parked_              = std::make_unique<std::atomic<std::uint64_t>[]>(parkedWords_);
    for (unsigned word = 0; word < parkedWords_; ++word) {
        parked_[word].store(0, std::memory_order_relaxed);
    }
    queues_.reserve(slots);
    workers_.reserve(slots);
    for (unsigned i = 0; i < slots; ++i) {
        queues_.push_back(std::make_unique<WorkDeque>());
        auto worker  = std::make_unique<Worker>();
        worker->pool = this;
        worker->id   = i;
        workers_.push_back(std::move(worker));
    }
    outsideQueue_ = std::make_unique<WorkDeque>();
    if (threads_ == 1) {
        return;
    }
    thread_handles_.reserve(threads_ - 1);
    for (unsigned i = 0; i + 1 < threads_; ++i) {
        thread_handles_.push_back(std::make_unique<Thread>([this, i] {
            Worker &worker = *workers_[i];
            tl_pool        = this;
            tl_worker      = worker.id;
            runWorker(worker);
            tl_worker = kNotAWorker;
            tl_pool   = nullptr;
        }));
    }
    started_ = threads_ - 1;
}

WorkPool::~WorkPool() {
    const bool selfAttached = tl_pool == this;
    stop();
    if (selfAttached) {
        tl_pool   = nullptr;
        tl_worker = kNotAWorker;
    }
}

unsigned WorkPool::currentWorker() const noexcept {
    return tl_pool == this ? tl_worker : kNotAWorker;
}

bool WorkPool::attachCurrentThread() {
    if (tl_pool != nullptr || stopping_.load(std::memory_order_acquire)) {
        return false;
    }
    tl_pool   = this;
    tl_worker = threads_ - 1; // the participant slot, after the threads that were started
    Worker &worker = *workers_[tl_worker];
    if constexpr (camel::profile::kProfile) {
        worker.cpuBaseNs = threadCpuNanos();
    }
    // The caller runs its own chain the moment it has a slot: from here on its time is its own
    // work until it reaches a join.
    enterActivity(worker, kActivityOwn);
    return true;
}

void WorkPool::detachCurrentThread() {
    if (tl_pool == this && tl_worker == threads_ - 1) {
        enterActivity(*workers_[tl_worker], kActivityGone);
        tl_worker = kNotAWorker;
        tl_pool   = nullptr;
    }
}

void WorkPool::push(const WorkToken &token) { pushToken(token, nullptr); }

void WorkPool::push(const WorkToken &token, JoinGroup &group) { pushToken(token, &group); }

void WorkPool::pushToken(const WorkToken &token, JoinGroup *group) {
    if (group != nullptr) {
        group->state_.fetch_add(1, std::memory_order_release);
    }
    WorkToken queued  = token;
    queued.group      = group;
    const unsigned me = currentWorker();
    if (me != kNotAWorker) {
        queues_[me]->push(queued);
    } else {
        outsideQueue_->push(queued);
    }
    countersFor(me).forks.fetch_add(1, std::memory_order_relaxed);
    // Full order after the enqueue. A searcher that sees nobody looking and no parked thread has
    // already left its last scan behind its own seq_cst decrement of `searching_`; this fence and
    // that ordering make one of the two see the other, so a push cannot fall between a worker's
    // last look and its park without setting its parked bit first.
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (searching_.load(std::memory_order_seq_cst) == 0) {
        wakeOne();
    }
}

bool WorkPool::tryPop(WorkToken &out) {
    const unsigned me = currentWorker();
    if (me == kNotAWorker) {
        return false; // a caller outside the pool has no own queue to pop
    }
    if (queues_[me]->pop(out)) {
        countersFor(me).selfPops.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    return false;
}

bool WorkPool::tryPop(void *payload, WorkToken &out) {
    const unsigned me = currentWorker();
    if (me == kNotAWorker) {
        return false;
    }
    if (queues_[me]->popIf(payload, out)) {
        countersFor(me).selfPops.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    return false;
}

void WorkPool::completeOwned(const WorkToken &token) {
    // The caller ran the token itself. Its group has no parked waiter (the join that would wait
    // for it is this same call), so finishGroup wakes nobody.
    finishGroup(token.group);
}

bool WorkPool::trySteal(WorkToken &out) {
    const unsigned me    = currentWorker();
    const unsigned count = static_cast<unsigned>(queues_.size());
    // Start at the queue of whoever last took one of this worker's tokens (1.6), then go round.
    unsigned first = count == 0 ? 0u : (me == kNotAWorker ? 0u : (me + 1) % count);
    if (me != kNotAWorker && !workers_.empty()) {
        const unsigned preferred = workers_[me]->lastThief.load(std::memory_order_relaxed);
        if (preferred != kNotAWorker && preferred != me && preferred < count) {
            first = preferred;
        }
    }
    for (unsigned step = 0; step < count; ++step) {
        const unsigned victim = (first + step) % count;
        if (victim == me) {
            continue;
        }
        if (queues_[victim]->steal(out)) {
            countersFor(me).stolen.fetch_add(1, std::memory_order_relaxed);
            if (me != kNotAWorker) {
                workers_[me]->claimedAtNanos.store(
                    static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                   Clock::now().time_since_epoch())
                                                   .count()),
                    std::memory_order_relaxed);
                workers_[victim]->lastThief.store(me, std::memory_order_relaxed);
            }
            return true;
        }
    }
    if (outsideQueue_->steal(out)) {
        countersFor(me).stolen.fetch_add(1, std::memory_order_relaxed);
        if (me != kNotAWorker) {
            // The same stamp as the ring's path: the count of taken-to-started is only a reading
            // when every token that was taken has one.
            workers_[me]->claimedAtNanos.store(
                static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                               Clock::now().time_since_epoch())
                                               .count()),
                std::memory_order_relaxed);
        }
        return true;
    }
    return false;
}

bool WorkPool::tryTake(WorkToken &out, bool &taken) {
    if (tryPop(out)) {
        taken = false;
        return true;
    }
    if (trySteal(out)) {
        taken = true;
        return true;
    }
    return false;
}

bool WorkPool::runOne() {
    WorkToken token;
    bool taken = false;
    if (!tryTake(token, taken)) {
        return false;
    }
    runToken(token, taken);
    return true;
}

void WorkPool::runToken(const WorkToken &token, bool taken) {
    const unsigned me = currentWorker();
    Worker *worker    = me == kNotAWorker ? nullptr : workers_[me].get();
    const auto start  = Clock::now();
    if (worker != nullptr) {
        // A token taken from another queue is help; one the participant's own queue held is its
        // own work. Whatever runs beneath the token (a join it reaches, the tokens that join
        // takes) is still that token's work: nested runs make no activity of their own.
        enterActivity(*worker, taken ? kActivityHelp : kActivityOwn);
    }
    if (taken && worker != nullptr) {
        const std::uint64_t claimed = worker->claimedAtNanos.load(std::memory_order_relaxed);
        const std::uint64_t now     = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(start.time_since_epoch()).count());
        if (now >= claimed) {
            countersFor(me).takeToStartNs.fetch_add(now - claimed, std::memory_order_relaxed);
        }
    }
    if (token.run != nullptr) {
        token.run(token.payload);
    }
    if (worker != nullptr) {
        enterActivity(*worker, kActivityStop);
    }
    finishGroup(token.group);
}

void WorkPool::finishGroup(void *raw) {
    if (raw == nullptr) {
        return;
    }
    JoinGroup *group = static_cast<JoinGroup *>(raw);
    // One decrement both lowers the unfinished count and reads who, if anyone, is waiting. The
    // waiter may be asleep on its own parking spot; it is named by the word's high half, and the
    // group is not touched again after the decrement: it may be on the waiter's stack and already
    // gone when the finisher returns.
    const std::uint64_t before  = group->state_.fetch_sub(1, std::memory_order_seq_cst);
    const std::uint64_t pending = before & JoinGroup::kPendingMask;
    const std::uint32_t waiterPlus =
        static_cast<std::uint32_t>((before >> JoinGroup::kWaiterShift) & 0xffffffffu);
    if (pending == 1 && waiterPlus != 0) {
        wakeSlot(waiterPlus - 1);
    }
}

void WorkPool::runTask(void *raw) {
    Task *task                 = static_cast<Task *>(raw);
    std::function<void()> body = std::move(task->body);
    // The body finishes before the token's group count falls, so a join that sees zero can
    // release the task.
    body();
}

WorkPool::Counters &WorkPool::countersFor(unsigned id) noexcept {
    if (id == kNotAWorker || id >= workers_.size()) {
        return outsideCounters_;
    }
    return workers_[id]->counters;
}

void WorkPool::parkSelf(unsigned id) {
    Worker &worker = *workers_[id];
    worker.wake.store(1, std::memory_order_release);
    parked_[id >> 6].fetch_or(1ull << (id & 63u), std::memory_order_seq_cst);
}

void WorkPool::unparkSelf(unsigned id) {
    parked_[id >> 6].fetch_and(~(1ull << (id & 63u)), std::memory_order_seq_cst);
    workers_[id]->wake.store(0, std::memory_order_release);
}

void WorkPool::wakeThread(Worker &worker) {
    // libstdc++'s atomic wait notifier checks its waiter count before deciding whether to enter
    // the kernel (`std::__detail::__notify_impl`; the header-only implementation in older libstdc++
    // calls it `_M_notify`), and a release store of 0 on x86 can still sit in the store buffer
    // when that check runs, so the notifier can see no waiter, skip the wake, and the waiter can
    // then sleep on the old 1. The exchange with seq_cst orders the 0 before that check: a waiter
    // that has already counted itself in is seen and woken, and one that counts itself in later
    // reads the 0 and does not wait. Keep this the one place that writes a parking word to 0 and
    // notifies it.
    worker.wake.exchange(0, std::memory_order_seq_cst);
    worker.wake.notify_one();
}

void WorkPool::wakeSlot(unsigned id) {
    if (id >= workers_.size()) {
        return;
    }
    parked_[id >> 6].fetch_and(~(1ull << (id & 63u)), std::memory_order_seq_cst);
    wakeThread(*workers_[id]);
}

void WorkPool::wakeOne() {
    for (unsigned word = 0; word < parkedWords_; ++word) {
        std::uint64_t bits = parked_[word].load(std::memory_order_seq_cst);
        while (bits != 0) {
            const unsigned bit       = static_cast<unsigned>(std::countr_zero(bits));
            const std::uint64_t mask = 1ull << bit;
            const std::uint64_t old  = parked_[word].fetch_and(~mask, std::memory_order_seq_cst);
            if ((old & mask) != 0) {
                const unsigned id = word * 64u + bit;
                if (id < workers_.size()) {
                    wakeThread(*workers_[id]);
                }
                return;
            }
            bits = old & ~mask;
        }
    }
}

bool WorkPool::ensureJoinWaiter(JoinGroup &group, unsigned id) {
    const std::uint64_t mine = (static_cast<std::uint64_t>(id) + 1u) << JoinGroup::kWaiterShift;
    std::uint64_t state      = group.state_.load(std::memory_order_seq_cst);
    for (;;) {
        const std::uint32_t waiter = static_cast<std::uint32_t>(state >> JoinGroup::kWaiterShift);
        if (waiter != 0) {
            return waiter == static_cast<std::uint32_t>(id + 1u);
        }
        if ((state & JoinGroup::kPendingMask) == 0) {
            return true;
        }
        if (group.state_.compare_exchange_weak(
                state,
                state | mine,
                std::memory_order_seq_cst,
                std::memory_order_seq_cst)) {
            return true;
        }
    }
}

void WorkPool::runWorker(Worker &worker) {
    const unsigned id = worker.id;
    if constexpr (camel::profile::kProfile) {
        worker.cpuBaseNs = threadCpuNanos();
    }
    // From here until it leaves, the participant is not doing any work: looking for a token,
    // waiting for one, or parked. Running a token is what makes the time its own or help.
    enterActivity(worker, kActivityStop);
    for (;;) {
        if (stopping_.load(std::memory_order_acquire)) {
            break;
        }
        if (runOne()) {
            continue;
        }
        // Publish "looking" before the scans. A push that sees this nonzero leaves its token to
        // one of the searchers: a searcher that then stops looking decrements before its last
        // complete scan, so a push ordered before that decrement is still in front of that scan.
        searching_.fetch_add(1, std::memory_order_seq_cst);
        bool found = false;
        WorkToken token;
        bool taken = false;
        for (unsigned round = 0; round < kSpinRounds; ++round) {
            if (stopping_.load(std::memory_order_acquire)) {
                break;
            }
            if (tryTake(token, taken)) {
                found = true;
                break;
            }
            relaxCpu();
        }
        if (found) {
            // Stop counting as a searcher before running the token: a participant that is running
            // work is not looking, and a pusher must be able to wake a parked one meanwhile.
            // Counting a runner as a searcher would hide a parked participant from the pusher
            // for the whole run of its token.
            const unsigned before = searching_.fetch_sub(1, std::memory_order_seq_cst);
            if (before == 1) {
                wakeOne();
            }
            runToken(token, taken);
            continue;
        }
        if (stopping_.load(std::memory_order_acquire)) {
            searching_.fetch_sub(1, std::memory_order_seq_cst);
            break;
        }
        // Register this thread parked, drop the searching count, then look at every queue one
        // last time. A pusher ordered after the decrement sees the parked bit and wakes someone;
        // one ordered before it is in front of this last scan. The order is what makes a push
        // between the last look and the wait either visible here or a wakeup. As in the spin, the
        // token found by that last look is run only after the parked bit is cleared, so the pool
        // never counts a running participant as parked or searching.
        parkSelf(id);
        const unsigned before = searching_.fetch_sub(1, std::memory_order_seq_cst);
        const bool last       = before == 1;
        bool took             = false;
        if (tryTake(token, taken)) {
            took = true;
        }
        if (took) {
            unparkSelf(id);
            if (last) {
                wakeOne();
            }
            runToken(token, taken);
            continue;
        }
        if (stopping_.load(std::memory_order_acquire)) {
            unparkSelf(id);
            break;
        }
        // The CPU spent looking (the spin above, the last look) is in the reading a participant
        // that parks has earned before it sleeps: take the sample now, so a reader while it is
        // parked sees the whole of it, not only what the last wake-up had recorded.
        sampleThreadCpu(worker);
        while (worker.wake.load(std::memory_order_acquire) == 1 &&
               (parked_[id >> 6].load(std::memory_order_acquire) & (1ull << (id & 63u))) != 0) {
            worker.wake.wait(1, std::memory_order_acquire);
        }
        unparkSelf(id);
        if (stopping_.load(std::memory_order_acquire)) {
            break;
        }
    }
    enterActivity(worker, kActivityGone);
}

void WorkPool::stop() {
    if (thread_handles_.empty()) {
        stopping_.store(true, std::memory_order_release);
        return;
    }
    stopping_.store(true, std::memory_order_release);
    for (unsigned id = 0; id < workers_.size(); ++id) {
        wakeSlot(id);
    }
    for (auto &handle : thread_handles_) {
        handle->thread.join();
    }
    thread_handles_.clear();
    started_ = 0;
}

void WorkPool::fork(JoinGroup &group, std::function<void()> body) {
    if (started_ == 0) {
        // One thread: the fork is the call. Nothing is pushed and nothing has to be waited for.
        body();
        return;
    }
    auto task   = std::make_unique<Task>();
    task->body  = std::move(body);
    task->group = &group;
    void *raw   = task.get();
    {
        std::lock_guard<std::mutex> lock(taskMutex_);
        tasks_.push_back(std::move(task));
        taskCount_.fetch_add(1, std::memory_order_release);
    }
    WorkToken token;
    token.payload = raw;
    token.run     = &WorkPool::runTask;
    push(token, group);
}

void WorkPool::join(JoinGroup &group, bool helpOwn) {
    const auto start = Clock::now();
    if (currentWorker() == kNotAWorker) {
        // A joining caller takes the participant slot when it has not attached; it then has a
        // parking word the finisher can wake.
        attachCurrentThread();
    }
    const unsigned me = currentWorker();
    Worker *worker    = me == kNotAWorker ? nullptr : workers_[me].get();
    // Waiting for the group is being stopped: the chain or token the joiner was in is set aside
    // for the wait. A token the loop takes and runs is own or help again for as long as it runs,
    // and the activity the joiner had is restored when the group is done.
    const unsigned savedActivity = worker != nullptr ? worker->activity : kActivityGone;
    if (worker != nullptr) {
        enterActivity(*worker, kActivityStop);
    }
    bool woken = false;
    for (;;) {
        if (stopping_.load(std::memory_order_acquire)) {
            break;
        }
        const bool pending =
            (group.state_.load(std::memory_order_seq_cst) & JoinGroup::kPendingMask) != 0;
        if (!pending && !woken) {
            break;
        }
        // With helpOwn false the caller does not pop its own queue: it helps with the oldest token
        // of another queue and waits. A pool of one has no such token, so it keeps the old path.
        bool helped = false;
        if (!helpOwn && started_ != 0) {
            // When the stack is tight, helping would stack another chain on this one: wait for the
            // thread that is already running it instead (1.6).
            if (!nativeStackIsTightForHelp()) {
                WorkToken token;
                if (trySteal(token)) {
                    runToken(token, true);
                    helped = true;
                }
            }
        } else if (runOne()) {
            helped = true;
        }
        if (helped) {
            woken = false;
            continue;
        }
        if (stopping_.load(std::memory_order_acquire)) {
            break;
        }
        if (!pending) {
            // A wake with nothing left to help: the group finished while this caller was waking.
            woken = false;
            break;
        }
        if (me == kNotAWorker) {
            // Another thread holds the only participant slot; without a parking word this join
            // can only keep helping or yield until the group ends.
            std::this_thread::yield();
            woken = false;
            continue;
        }
        if (!ensureJoinWaiter(group, me)) {
            // A second joiner on the same group: the one-word waiter field names the first, so
            // this one keeps helping instead of parking on a wakeup that cannot come.
            std::this_thread::yield();
            woken = false;
            continue;
        }
        // Park, then look at the group's word once more: the finisher decrements and reads the
        // waiter in one operation, so a finish before this look is visible here and a finish after
        // it sees this waiter and wakes this parking spot. A push that wakes a parked joiner is
        // treated as a request to help once more, so a token cannot be stranded by a wake meant
        // for join completion.
        parkSelf(me);
        // The last complete look after setting the parked bit: work pushed while this joiner was
        // finishing its previous look is either still in front of this scan, or the pusher sees
        // the bit and wakes this participant. A join that finds a token here helps with it before
        // deciding whether the group is done or it should wait.
        bool took = false;
        if (!helpOwn && started_ != 0) {
            if (!nativeStackIsTightForHelp()) {
                WorkToken token;
                if (trySteal(token)) {
                    runToken(token, true);
                    took = true;
                }
            }
        } else if (runOne()) {
            took = true;
        }
        if (took) {
            unparkSelf(me);
            woken = false;
            continue;
        }
        if ((group.state_.load(std::memory_order_seq_cst) & JoinGroup::kPendingMask) == 0) {
            unparkSelf(me);
            woken = true;
            continue;
        }
        if (stopping_.load(std::memory_order_acquire)) {
            // stop() may have passed this participant's slot before it was registered; without
            // this look the joiner could wait on a wake that was already sent.
            unparkSelf(me);
            break;
        }
        sampleThreadCpu(*workers_[me]);
        while (workers_[me]->wake.load(std::memory_order_acquire) == 1 &&
               (parked_[me >> 6].load(std::memory_order_acquire) & (1ull << (me & 63u))) != 0) {
            workers_[me]->wake.wait(1, std::memory_order_acquire);
        }
        unparkSelf(me);
        woken = true;
    }
    countersFor(me).joinWaitNs.fetch_add(sinceNanos(start), std::memory_order_relaxed);
    if (worker != nullptr) {
        enterActivity(*worker, savedActivity);
    }
    if ((group.state_.load(std::memory_order_acquire) & JoinGroup::kPendingMask) == 0 &&
        taskCount_.load(std::memory_order_acquire) != 0) {
        // The high-level fork keeps its tasks in this pool's list. A join of the bytecode
        // hand-off's groups has no such task, so it does not take this shared lock at all.
        std::lock_guard<std::mutex> lock(taskMutex_);
        const std::size_t before = tasks_.size();
        tasks_.erase(
            std::remove_if(
                tasks_.begin(),
                tasks_.end(),
                [&group](const std::unique_ptr<Task> &task) { return task->group == &group; }),
            tasks_.end());
        const std::size_t removed = before - tasks_.size();
        if (removed != 0) {
            taskCount_.fetch_sub(static_cast<unsigned>(removed), std::memory_order_relaxed);
        }
    }
}

void WorkPool::enterActivity(Worker &worker, unsigned activity) {
    if (activity == worker.activity) {
        return;
    }
    const std::uint64_t now   = steadyNanos();
    const std::uint64_t word  = worker.activityWord.load(std::memory_order_relaxed);
    const unsigned was        = static_cast<unsigned>(word & kActivityMask);
    const std::uint64_t began = word >> 2;
    if (was != kActivityGone && began != 0 && now > began) {
        const std::uint64_t spent = now - began;
        if (was == kActivityOwn) {
            worker.ownNanos.fetch_add(spent, std::memory_order_relaxed);
        } else if (was == kActivityHelp) {
            worker.helpNanos.fetch_add(spent, std::memory_order_relaxed);
        } else if (was == kActivityStop) {
            worker.idleNanos.fetch_add(spent, std::memory_order_relaxed);
        }
    }
    worker.activity = activity;
    worker.activityWord.store(
        activity == kActivityGone ? 0 : ((now << 2) | activity),
        std::memory_order_release);
    if constexpr (camel::profile::kProfile) {
        sampleThreadCpu(worker);
    }
}

void WorkPool::sampleThreadCpu(Worker &worker) {
    if constexpr (camel::profile::kProfile) {
        const std::uint64_t now = threadCpuNanos();
        if (now >= worker.cpuBaseNs) {
            worker.cpuNanos.store(now - worker.cpuBaseNs, std::memory_order_relaxed);
        }
    }
}

WorkPoolStats WorkPool::stats() const {
    WorkPoolStats out;
    const std::uint64_t now = steadyNanos();
    out.windowNs            = now > openedAtNs_ ? now - openedAtNs_ : 0;
    const auto add = [&out](const Counters &counters) {
        out.forks += counters.forks.load(std::memory_order_relaxed);
        out.selfPops += counters.selfPops.load(std::memory_order_relaxed);
        out.stolen += counters.stolen.load(std::memory_order_relaxed);
        out.takeToStartNs += counters.takeToStartNs.load(std::memory_order_relaxed);
        out.joinWaitNs += counters.joinWaitNs.load(std::memory_order_relaxed);
    };
    add(outsideCounters_);
    const std::size_t count = workers_.size();
    out.ownNs.assign(count, 0);
    out.helpNs.assign(count, 0);
    out.idleNs.assign(count, 0);
    out.cpuNs.assign(count, 0);
    const unsigned me = currentWorker();
    for (std::size_t i = 0; i < count; ++i) {
        Worker &worker = *workers_[i];
        add(worker.counters);
        if (i == me) {
            // The reading thread's own row: sample its CPU at this instant, not at its last change
            // of activity.
            sampleThreadCpu(worker);
        }
        std::uint64_t own  = worker.ownNanos.load(std::memory_order_relaxed);
        std::uint64_t help = worker.helpNanos.load(std::memory_order_relaxed);
        std::uint64_t stop = worker.idleNanos.load(std::memory_order_relaxed);
        // The activity the thread is in now has not been folded into its column yet: add the
        // stretch since it began, so the three columns end at this reading.
        const std::uint64_t word  = worker.activityWord.load(std::memory_order_acquire);
        const unsigned activity   = static_cast<unsigned>(word & kActivityMask);
        const std::uint64_t began = word >> 2;
        if (activity != kActivityGone && began != 0 && now > began) {
            const std::uint64_t stretch = now - began;
            if (activity == kActivityOwn) {
                own += stretch;
            } else if (activity == kActivityHelp) {
                help += stretch;
            } else if (activity == kActivityStop) {
                stop += stretch;
            }
        }
        out.ownNs[i]  = own;
        out.helpNs[i] = help;
        out.idleNs[i] = stop;
        out.cpuNs[i]  = worker.cpuNanos.load(std::memory_order_relaxed);
    }
    return out;
}

void WorkPool::printStats(const char *label) const {
    const WorkPoolStats numbers = stats();
    std::uint64_t own = 0, help = 0, idle = 0;
    for (std::size_t i = 0; i < numbers.ownNs.size(); ++i) {
        own += numbers.ownNs[i];
        help += numbers.helpNs[i];
        idle += numbers.idleNs[i];
    }
    std::fprintf(
        stderr,
        "WORK_POOL_STATS pool=%s threads=%u forks=%" PRIu64 " selfPops=%" PRIu64 " stolen=%" PRIu64
        " takeToStartNs=%" PRIu64 " joinWaitNs=%" PRIu64 " ownNs=%" PRIu64 " helpNs=%" PRIu64
        " idleNs=%" PRIu64 "\n",
        label == nullptr ? "work pool" : label,
        threads_,
        numbers.forks,
        numbers.selfPops,
        numbers.stolen,
        numbers.takeToStartNs,
        numbers.joinWaitNs,
        own,
        help,
        idle);
}

} // namespace camel::execute