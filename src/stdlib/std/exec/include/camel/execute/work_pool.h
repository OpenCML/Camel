// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The work-stealing pool `std::prl` sits on: one double-ended queue per worker, tokens pushed at
// the bottom and popped there by their own worker, taken at the top -- the oldest -- by anyone
// else. A fork is a token pushed, not a task allocated: the forking thread writes one pointer and
// carries on with its own chain, and an idle worker takes the token and runs it.
//
// Two layers, as the schedule's 1.12 asks. The low level is `WorkToken` and the queue: a back end
// pushes the segment it forked and takes the next one to run; a token can name a `JoinGroup`, whose
// count falls when it finishes. The high level is `fork`/`join` for C++ code (parallel compilation,
// 3.3): the token carries a task this pool owns, so a caller with no interpreter still gets "run
// these closures, and wait for the ones I forked".
//
// Waiting and helping follow 1.6: a join first helps -- it takes the oldest token from a queue,
// starting with the queue of the worker that last took one of its own -- and stops only when its
// group is done; a worker that finds nothing spins briefly and then blocks on the system's wait,
// and a new token or a finished task wakes it.
//
// The counting is `stats`: what a profile build prints (SCH:98 asks for the cost of every task
// that was taken: the nanoseconds from taken to started are here).

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace camel::execute {

/// A token: one forked piece of work waiting to be taken.
///
/// The pool copies a token into and out of a queue slot and never looks inside `payload` or `run`,
/// so those are whatever the layer above agrees they are: for a back end, the segment of the graph
/// it forked; for `fork`, the task this pool made. It reads only `group`, which push sets.
struct WorkToken {
    /// The work: a pointer to a forked segment's frame, or to the pool's task.
    void *payload = nullptr;
    /// What to do with it when it is taken. A null `run` is a token that only marks a place: the
    /// queue's own tests push those.
    void (*run)(void *) = nullptr;
    /// The group this token counts toward, or null. `push(token, group)` sets it and the pool
    /// lowers the count when the token finishes; a caller pushing a token itself leaves it null.
    void *group = nullptr;
};

/// What the pool counted. Read it after `waitForIdle()` or before the destructor.
struct WorkPoolStats {
    std::uint64_t forks         = 0;   ///< tokens pushed
    std::uint64_t selfPops      = 0;   ///< tokens popped at the bottom by their own worker
    std::uint64_t stolen        = 0;   ///< tokens taken at the top by another worker
    std::uint64_t takeToStartNs = 0;   ///< sum over taken tokens of "taken" to "started"
    std::uint64_t joinWaitNs    = 0;   ///< sum over joins of the nanoseconds they waited
    std::vector<std::uint64_t> ownNs;  ///< per worker: running its own tokens
    std::vector<std::uint64_t> helpNs; ///< per worker: running tokens taken from others
    std::vector<std::uint64_t> idleNs; ///< per worker: stopped, waiting for a token
};

/// One worker's queue: Chase--Lev. The owner pushes and pops at the bottom; anyone else steals at
/// the top, which is the oldest token it holds. A slot is the fields of a token, and the payload
/// pointer is written last, with release, so a thief that reads it has the run function and group
/// too.
class WorkDeque {
  public:
    /// Tokens the ring holds before `overflow_` takes over. The overflow path is a pressure valve,
    /// not a rule: it keeps the pool correct when a program forks deeper than a program does, and
    /// it is not on the path a profile build measures.
    static constexpr std::size_t kCapacity = 4096;
    static constexpr std::size_t kMask     = kCapacity - 1;

    WorkDeque()                             = default;
    WorkDeque(const WorkDeque &)            = delete;
    WorkDeque &operator=(const WorkDeque &) = delete;

    /// Push at the bottom: the newest token, the one the owner pops first.
    void push(const WorkToken &token);

    /// Pop at the bottom: the newest token, or nothing. Only the owning worker calls this.
    bool pop(WorkToken &out);

    /// Pop at the bottom if the newest token is the one with `payload`; false leaves the queue as
    /// it was. A caller that offers several tokens and takes back only the one its join names
    /// needs this: another thread may have taken that one while a later offer still waits.
    bool popIf(void *payload, WorkToken &out);

    /// Take at the top: the oldest token, or nothing. Any thread may call this.
    bool steal(WorkToken &out);

    /// Whether the queue holds no token. A snapshot: a push may follow it.
    bool empty() const;
    /// How many tokens the queue holds. A snapshot, for the tests and the profile line.
    std::size_t size() const;

  private:
    struct Slot {
        std::atomic<void *> payload{nullptr};
        void (*run)(void *) = nullptr;
        void *group         = nullptr;
    };

    Slot slots_[kCapacity];
    std::atomic<std::size_t> bottom_{0};
    std::atomic<std::size_t> top_{0};

    // What the ring cannot hold. `overflowMutex_` is the only lock on a queue, and no fast path
    // takes it.
    mutable std::mutex overflowMutex_;
    std::vector<WorkToken> overflow_;

    void pushOverflow(const WorkToken &token);
    bool popOverflow(WorkToken &out);
};

/// The pool: the workers, their queues, the waking, and the high-level `fork`/`join`.
///
/// A pool of one thread starts no thread at all: `fork` runs the work on the caller and `join`
/// returns at once, so a program on one core pays the fork's dispatch and nothing else (1.5).
class WorkPool {
  public:
    class JoinGroup;

    /// The workers a pool starts when the caller names none: the cores this machine gives a
    /// process, and never fewer than one.
    static unsigned hardwareThreads() noexcept;

    explicit WorkPool(unsigned threads = hardwareThreads());
    ~WorkPool();

    WorkPool(const WorkPool &)            = delete;
    WorkPool &operator=(const WorkPool &) = delete;

    /// The threads the pool started. Zero when `threads() == 1`: there is nothing to start.
    unsigned startedThreads() const noexcept { return started_; }
    /// The number of threads asked for (1 means "run the work here").
    unsigned threads() const noexcept { return threads_; }

    /// The worker this thread is. `kNotAWorker` for a thread outside the pool.
    static constexpr unsigned kNotAWorker = ~0u;
    unsigned currentWorker() const noexcept;

    /// Let the calling thread take part as a worker without a thread of its own: it gets its own
    /// queue (the bottom of that queue is what a caller that hands segments over pops at its
    /// joins) and is counted with the pool's workers. False for a pool of one thread, which has
    /// no second thread to take anything, and for a thread already in a pool. The caller detaches
    /// before the pool is destroyed.
    bool attachCurrentThread();
    void detachCurrentThread();

    // -- the low level: tokens and queues --------------------------------------------------------

    /// Push a token with no group: the caller's own queue when it is a worker, the shared outside
    /// queue when it is not. The ring path allocates nothing.
    void push(const WorkToken &token);

    /// Push a token into `group`: the group's count rises before the token is queued, and the
    /// worker that runs it lowers the count and wakes the join when it finishes. A pool of one
    /// thread queues it as `push` does; the joining caller runs it.
    void push(const WorkToken &token, JoinGroup &group);

    /// Pop the caller's newest token. Only meaningful on a worker thread.
    bool tryPop(WorkToken &out);

    /// Pop the caller's newest token only if its payload is `payload`; false otherwise. Used by a
    /// caller's join to keep a token the thread offered (the one its record names) and leave any
    /// later offer in the queue.
    bool tryPop(void *payload, WorkToken &out);

    /// Finish a token the caller popped and ran itself instead of leaving it to `run`: lower the
    /// pool's outstanding count and the token's join group, exactly as `runOne` would have after
    /// the run. The caller ran the work between the pop and this call; the token is not queued
    /// anywhere any more.
    void completeOwned(const WorkToken &token);

    /// Take the oldest token of a queue that is not the caller's, or nothing. A worker looks first
    /// at the queue of whoever last took one of its own tokens (1.6).
    bool trySteal(WorkToken &out);

    /// Run one token if there is one: the caller's own first, then the oldest anywhere. Answers
    /// whether it ran anything.
    bool runOne();

    /// Block until every queue is empty and no worker is running a token. For a thread outside the
    /// pool that pushed tokens and has no group to join.
    void waitForIdle();

    /// Wake every worker and ask it to stop. The destructor calls this and joins the threads.
    void stop();

    // -- the high level: fork and join -----------------------------------------------------------

    /// The tokens a join waits on: how many of a group have been pushed and not finished.
    class JoinGroup {
      public:
        JoinGroup()                             = default;
        JoinGroup(const JoinGroup &)            = delete;
        JoinGroup &operator=(const JoinGroup &) = delete;

      private:
        friend class WorkPool;
        std::atomic<int> pending_{0}; ///< pushed through the group and not finished
        std::uint64_t waitNs_ = 0;    ///< the join's own wait, added to the pool's total
    };

    /// Fork `body`: one token in `group`, and the task it points at belongs to this pool. A pool
    /// of one thread runs `body` here and now; otherwise the caller carries on and an idle worker
    /// may take the token.
    void fork(JoinGroup &group, std::function<void()> body);

    /// Wait until every token pushed into `group`, by `fork` or `push(token, group)`, has
    /// finished, helping with whatever is on the pool's queues meanwhile. With `helpOwn` false the
    /// caller helps only with tokens taken from other queues and never pops its own: the
    /// `fanout_all` reading, where every forked token is to run on another thread.
    void join(JoinGroup &group, bool helpOwn = true);

    /// The numbers.
    WorkPoolStats stats() const;
    /// One line for a profile build, on stderr so a program's own output stays clean.
    void printStats(const char *label = nullptr) const;

  private:
    struct Task;
    struct Worker;

    unsigned threads_ = 1;
    unsigned started_ = 0;

    std::vector<std::unique_ptr<WorkDeque>> queues_;
    std::vector<std::unique_ptr<Worker>> workers_;
    /// The queue a caller that is not a worker pushes to, and that anyone may steal from.
    std::unique_ptr<WorkDeque> outsideQueue_;

    // The waking. `epoch_` counts pushes and finishes; a sleeper waits for it to change, so a push
    // anywhere wakes one worker and a finished task wakes the joiners.
    std::mutex wakeMutex_;
    std::condition_variable wakeCv_;
    std::uint64_t epoch_ = 0;
    std::atomic<bool> stopping_{false};
    /// Tasks forked and not finished: what `waitForIdle` and the joins watch.
    std::atomic<std::int64_t> outstanding_{0};
    /// Workers running a token right now, so `waitForIdle` knows the queues are not the whole
    /// story.
    std::atomic<int> running_{0};

    std::atomic<std::uint64_t> forks_{0};
    std::atomic<std::uint64_t> selfPops_{0};
    std::atomic<std::uint64_t> stolen_{0};
    std::atomic<std::uint64_t> takeToStartNs_{0};
    std::atomic<std::uint64_t> joinWaitNs_{0};

    /// The tasks `fork` made. A token that is never taken still has its task released here.
    mutable std::mutex taskMutex_;
    std::vector<std::unique_ptr<Task>> tasks_;

    /// The threads, one per worker. Defined in the source: it owns a big-stack thread, which the
    /// header does not need to name.
    struct Thread;
    std::vector<std::unique_ptr<Thread>> thread_handles_;

    void notify();
    void pushToken(const WorkToken &token, JoinGroup *group);
    void finishGroup(void *group);
    void runWorker(Worker &worker);
    void runToken(const WorkToken &token, bool taken);
    static void runTask(void *task);
    /// Wait for the epoch to change, with the brief spin in front of it. Answers false when the
    /// pool is stopping.
    bool waitForWork();

    friend struct Worker;
};

/// The pool this thread is a worker of, or null. Set inside a worker thread only.
WorkPool *currentWorkPool() noexcept;

} // namespace camel::execute