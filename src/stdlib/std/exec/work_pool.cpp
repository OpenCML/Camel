// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/work_pool.h"

#include "camel/execute/limits.h"
#include "camel/utils/big_stack_thread.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <thread>
#include <utility>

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
    std::this_thread::yield();
#else
    std::this_thread::yield();
#endif
}

std::uint64_t sinceNanos(Clock::time_point start) noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
}

/// How long a worker spins before it blocks. A token is usually pushed and taken in the same
/// instant; a few thousand pauses cover that and cost nothing when it does not happen.
constexpr unsigned kSpinRounds = 2000;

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
        std::lock_guard<std::mutex> lock(overflowMutex_);
        if (overflow_.empty() || overflow_.back().payload != payload) {
            return false;
        }
        out = overflow_.back();
        overflow_.pop_back();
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
        std::lock_guard<std::mutex> lock(overflowMutex_);
        if (overflow_.empty()) {
            return false;
        }
        out = overflow_.front();
        overflow_.erase(overflow_.begin());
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
    std::size_t overflow     = 0;
    {
        std::lock_guard<std::mutex> lock(overflowMutex_);
        overflow = overflow_.size();
    }
    return (bottom > top ? bottom - top : 0) + overflow;
}

void WorkDeque::pushOverflow(const WorkToken &token) {
    std::lock_guard<std::mutex> lock(overflowMutex_);
    overflow_.push_back(token);
}

bool WorkDeque::popOverflow(WorkToken &out) {
    std::lock_guard<std::mutex> lock(overflowMutex_);
    if (overflow_.empty()) {
        return false;
    }
    out = overflow_.back();
    overflow_.pop_back();
    return true;
}

// ---------------------------------------------------------------------------------------------
// WorkPool
// ---------------------------------------------------------------------------------------------

struct WorkPool::Task {
    std::function<void()> body;
    JoinGroup *group = nullptr;
};

struct WorkPool::Worker {
    WorkPool *pool = nullptr;
    unsigned id    = 0;
    /// The worker that last took one of this worker's tokens: the queue a join looks at first.
    std::atomic<unsigned> lastThief{WorkPool::kNotAWorker};
    std::atomic<std::uint64_t> claimedAtNanos{0};
    std::atomic<std::uint64_t> ownNanos{0};
    std::atomic<std::uint64_t> helpNanos{0};
    std::atomic<std::uint64_t> idleNanos{0};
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
    // The last slot is the participant a caller attaches as (attachCurrentThread): a queue it
    // pushes and pops at the bottom and others steal from, and a row in the per-worker times. It
    // exists only with a second worker to take a token; a pool of one starts nothing.
    const unsigned slots = threads_ == 1 ? threads_ : threads_ + 1;
    queues_.reserve(slots);
    for (unsigned i = 0; i < slots; ++i) {
        queues_.push_back(std::make_unique<WorkDeque>());
    }
    outsideQueue_ = std::make_unique<WorkDeque>();
    if (threads_ == 1) {
        return;
    }
    workers_.reserve(slots);
    for (unsigned i = 0; i < slots; ++i) {
        auto worker  = std::make_unique<Worker>();
        worker->pool = this;
        worker->id   = i;
        workers_.push_back(std::move(worker));
    }
    thread_handles_.reserve(threads_);
    for (unsigned i = 0; i < threads_; ++i) {
        thread_handles_.push_back(std::make_unique<Thread>([this, i] {
            Worker &worker = *workers_[i];
            tl_pool        = this;
            tl_worker      = worker.id;
            runWorker(worker);
            tl_worker = kNotAWorker;
            tl_pool   = nullptr;
        }));
    }
    started_ = threads_;
}

WorkPool::~WorkPool() { stop(); }

unsigned WorkPool::currentWorker() const noexcept {
    return tl_pool == this ? tl_worker : kNotAWorker;
}

bool WorkPool::attachCurrentThread() {
    if (threads_ == 1 || tl_pool != nullptr || stopping_.load(std::memory_order_acquire)) {
        return false;
    }
    tl_pool   = this;
    tl_worker = threads_; // the participant slot, after the workers that were started
    return true;
}

void WorkPool::detachCurrentThread() {
    if (tl_pool == this && tl_worker == threads_) {
        tl_worker = kNotAWorker;
        tl_pool   = nullptr;
    }
}

void WorkPool::notify() {
    {
        std::lock_guard<std::mutex> lock(wakeMutex_);
        ++epoch_;
    }
    wakeCv_.notify_one();
}

void WorkPool::push(const WorkToken &token) { pushToken(token, nullptr); }

void WorkPool::push(const WorkToken &token, JoinGroup &group) { pushToken(token, &group); }

void WorkPool::pushToken(const WorkToken &token, JoinGroup *group) {
    if (group != nullptr) {
        group->pending_.fetch_add(1, std::memory_order_release);
    }
    WorkToken queued  = token;
    queued.group      = group;
    const unsigned me = currentWorker();
    if (me != kNotAWorker) {
        queues_[me]->push(queued);
    } else {
        outsideQueue_->push(queued);
    }
    forks_.fetch_add(1, std::memory_order_relaxed);
    outstanding_.fetch_add(1, std::memory_order_release);
    notify();
}

bool WorkPool::tryPop(WorkToken &out) {
    const unsigned me = currentWorker();
    if (me == kNotAWorker) {
        return false; // a caller outside the pool has no own queue to pop
    }
    if (queues_[me]->pop(out)) {
        selfPops_.fetch_add(1, std::memory_order_relaxed);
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
        selfPops_.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    return false;
}

void WorkPool::completeOwned(const WorkToken &token) {
    outstanding_.fetch_sub(1, std::memory_order_release);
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
            stolen_.fetch_add(1, std::memory_order_relaxed);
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
        stolen_.fetch_add(1, std::memory_order_relaxed);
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

bool WorkPool::runOne() {
    WorkToken token;
    if (tryPop(token)) {
        runToken(token, false);
        return true;
    }
    if (trySteal(token)) {
        runToken(token, true);
        return true;
    }
    return false;
}

void WorkPool::runToken(const WorkToken &token, bool taken) {
    const unsigned me = currentWorker();
    Worker *worker    = me == kNotAWorker ? nullptr : workers_[me].get();
    const auto start  = Clock::now();
    if (taken && worker != nullptr) {
        const std::uint64_t claimed = worker->claimedAtNanos.load(std::memory_order_relaxed);
        const std::uint64_t now     = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(start.time_since_epoch()).count());
        if (now >= claimed) {
            takeToStartNs_.fetch_add(now - claimed, std::memory_order_relaxed);
        }
    }
    running_.fetch_add(1, std::memory_order_acq_rel);
    if (token.run != nullptr) {
        token.run(token.payload);
    }
    running_.fetch_sub(1, std::memory_order_acq_rel);
    if (worker != nullptr) {
        const std::uint64_t spent = sinceNanos(start);
        if (taken) {
            worker->helpNanos.fetch_add(spent, std::memory_order_relaxed);
        } else {
            worker->ownNanos.fetch_add(spent, std::memory_order_relaxed);
        }
    }
    outstanding_.fetch_sub(1, std::memory_order_release);
    finishGroup(token.group);
}

void WorkPool::finishGroup(void *raw) {
    if (raw == nullptr) {
        return;
    }
    JoinGroup *group = static_cast<JoinGroup *>(raw);
    group->pending_.fetch_sub(1, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(wakeMutex_);
        ++epoch_;
    }
    wakeCv_.notify_all();
}

void WorkPool::runTask(void *raw) {
    Task *task                 = static_cast<Task *>(raw);
    std::function<void()> body = std::move(task->body);
    // The body finishes before the token's group count falls, so a join that sees zero can
    // release the task.
    body();
}

void WorkPool::runWorker(Worker &worker) {
    for (;;) {
        if (stopping_.load(std::memory_order_acquire)) {
            return;
        }
        if (runOne()) {
            continue;
        }
        bool found = false;
        for (unsigned round = 0; round < kSpinRounds; ++round) {
            if (runOne()) {
                found = true;
                break;
            }
            relaxCpu();
        }
        if (found) {
            continue;
        }
        // The count is read before the last look, not after it. A push puts its token in a queue
        // and then takes the lock to move the count: one that moves the count before this reading
        // left its token where the look below finds it, and one that moves it afterwards moves it
        // past this reading, so the wait does not sleep on it. Read after the look, a push landing
        // in between is part of what the thread remembers, and the thread blocks over a full queue:
        // a wakeup lost between "nothing there" and "block".
        std::uint64_t seen = 0;
        {
            std::lock_guard<std::mutex> lock(wakeMutex_);
            seen = epoch_;
        }
        if (runOne()) {
            continue;
        }
        std::unique_lock<std::mutex> lock(wakeMutex_);
        const auto idleStart = Clock::now();
        wakeCv_.wait(lock, [&] {
            return epoch_ != seen || stopping_.load(std::memory_order_acquire);
        });
        worker.idleNanos.fetch_add(sinceNanos(idleStart), std::memory_order_relaxed);
    }
}

bool WorkPool::waitForWork() {
    std::uint64_t seen = 0;
    {
        std::lock_guard<std::mutex> lock(wakeMutex_);
        seen = epoch_;
    }
    if (stopping_.load(std::memory_order_acquire)) {
        return false;
    }
    std::unique_lock<std::mutex> lock(wakeMutex_);
    wakeCv_.wait_for(lock, std::chrono::microseconds(500), [&] {
        return epoch_ != seen || stopping_.load(std::memory_order_acquire);
    });
    return !stopping_.load(std::memory_order_acquire);
}

void WorkPool::waitForIdle() {
    for (;;) {
        while (runOne()) {
        }
        if (outstanding_.load(std::memory_order_acquire) <= 0 &&
            running_.load(std::memory_order_acquire) == 0) {
            return;
        }
        if (!waitForWork()) {
            return;
        }
    }
}

void WorkPool::stop() {
    if (thread_handles_.empty()) {
        return;
    }
    stopping_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(wakeMutex_);
        ++epoch_;
    }
    wakeCv_.notify_all();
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
    }
    WorkToken token;
    token.payload = raw;
    token.run     = &WorkPool::runTask;
    push(token, group);
}

void WorkPool::join(JoinGroup &group, bool helpOwn) {
    const auto start = Clock::now();
    while (group.pending_.load(std::memory_order_acquire) > 0) {
        // With helpOwn false the caller does not pop its own queue: it helps with the oldest token
        // of another queue and waits. A pool of one has no such token, so it keeps the old path.
        if (!helpOwn && started_ != 0) {
            // When the stack is tight, helping would stack another chain on this one: wait for the
            // thread that is already running it instead (1.6).
            if (!nativeStackIsTightForHelp()) {
                WorkToken token;
                if (trySteal(token)) {
                    runToken(token, true);
                    continue;
                }
            }
        } else if (runOne()) {
            continue;
        }
        if (!waitForWork()) {
            break;
        }
    }
    group.waitNs_ += sinceNanos(start);
    joinWaitNs_.fetch_add(group.waitNs_, std::memory_order_relaxed);
    group.waitNs_ = 0;
    if (group.pending_.load(std::memory_order_acquire) == 0) {
        std::lock_guard<std::mutex> lock(taskMutex_);
        tasks_.erase(
            std::remove_if(
                tasks_.begin(),
                tasks_.end(),
                [&group](const std::unique_ptr<Task> &task) { return task->group == &group; }),
            tasks_.end());
    }
}

WorkPoolStats WorkPool::stats() const {
    WorkPoolStats out;
    out.forks         = forks_.load(std::memory_order_relaxed);
    out.selfPops      = selfPops_.load(std::memory_order_relaxed);
    out.stolen        = stolen_.load(std::memory_order_relaxed);
    out.takeToStartNs = takeToStartNs_.load(std::memory_order_relaxed);
    out.joinWaitNs    = joinWaitNs_.load(std::memory_order_relaxed);
    out.ownNs.resize(workers_.size());
    out.helpNs.resize(workers_.size());
    out.idleNs.resize(workers_.size());
    for (std::size_t i = 0; i < workers_.size(); ++i) {
        out.ownNs[i]  = workers_[i]->ownNanos.load(std::memory_order_relaxed);
        out.helpNs[i] = workers_[i]->helpNanos.load(std::memory_order_relaxed);
        out.idleNs[i] = workers_[i]->idleNanos.load(std::memory_order_relaxed);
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
        started_,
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