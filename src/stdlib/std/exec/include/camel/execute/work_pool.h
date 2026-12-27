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

/// What the pool counted. Read it before the destructor.
///
/// The three time columns are one partition of each participant's time in the pool: the time its
/// own work ran (`ownNs`), the time it ran a token taken from another participant's queue
/// (`helpNs`), and the time it was stopped -- looking for a token, waiting for one to be pushed, or
/// waiting at a join for a group to finish (`idleNs`). A participant's work includes whatever it
/// ran beneath it: a token run that itself joins and helps is still the work of the token run it
/// started in. The rows are the pool's participants in slot order; the calling thread is the last
/// one when it attached. The columns of a participant begin when its thread entered the pool, and
/// a reader adds the stretch since the last change of what it was doing.
struct WorkPoolStats {
    std::uint64_t forks         = 0;   ///< tokens pushed
    std::uint64_t selfPops      = 0;   ///< tokens popped at the bottom by their own worker
    std::uint64_t stolen        = 0;   ///< tokens taken at the top by another worker
    std::uint64_t takeToStartNs = 0;   ///< sum over taken tokens of "taken" to "started"
    std::uint64_t joinWaitNs    = 0;   ///< sum over joins of the nanoseconds they waited
    /// Nanoseconds from the pool's opening to the reading: the window the rows cover.
    std::uint64_t windowNs = 0;
    std::vector<std::uint64_t> ownNs;  ///< per worker: its own work running
    std::vector<std::uint64_t> helpNs; ///< per worker: a token taken from another's queue running
    std::vector<std::uint64_t> idleNs; ///< per worker: stopped, waiting for work or at a join
    /// Per worker: its thread's CPU time (user + system) since it entered the pool, kept only by a
    /// profile build (`camel/profile/build_mode.h`); zeros in Release.
    std::vector<std::uint64_t> cpuNs;
};

/// The calling thread's CPU time (user + system) in nanoseconds, from the platform's own thread
/// clock (Linux: `CLOCK_THREAD_CPUTIME_ID`, Windows: `GetThreadTimes`), or zero where the platform
/// has no such clock. Two readings delimit what a thread did, independent of what else the machine
/// was doing.
std::uint64_t threadCpuNanos() noexcept;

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
    // takes it. `overflowCount_` lets an empty queue say "nothing" without taking that lock.
    mutable std::mutex overflowMutex_;
    std::vector<WorkToken> overflow_;
    std::atomic<std::size_t> overflowCount_{0};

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

    /// The threads the pool started: `threads() - 1`, because the caller is the last participant.
    /// Zero when `threads() == 1`: there is nothing to start.
    unsigned startedThreads() const noexcept { return started_; }
    /// The number of participants asked for (1 means "run the work here"): the starting thread
    /// counts as one, and `threads() - 1` more are started.
    unsigned threads() const noexcept { return threads_; }

    /// The participant this thread is. `kNotAWorker` for a thread outside the pool.
    static constexpr unsigned kNotAWorker = ~0u;
    unsigned currentWorker() const noexcept;

    /// Let the calling thread take the last participant slot without a thread of its own: it gets
    /// its own queue (the bottom of that queue is what a caller that hands segments over pops at
    /// its joins) and is counted with the pool's participants. The slot exists down to a pool of
    /// one. False for a thread already in a pool or one that is stopping. `join` takes the slot
    /// itself when the caller has not attached. The caller detaches before the pool is destroyed
    /// (the destructor does it for a thread it finds still attached).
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
    /// token's join group exactly as `runOne` would have after the run. The caller ran the work
    /// between the pop and this call; the token is not queued anywhere any more.
    void completeOwned(const WorkToken &token);

    /// Take the oldest token of a queue that is not the caller's, or nothing. A worker looks first
    /// at the queue of whoever last took one of its own tokens (1.6).
    bool trySteal(WorkToken &out);

    /// Take one token without running it; `taken` says whether it came from another queue.
    bool tryTake(WorkToken &out, bool &taken);

    /// Run one token if there is one: the caller's own first, then the oldest anywhere. Answers
    /// whether it ran anything.
    bool runOne();

    /// Wake every participant and ask it to stop. The destructor calls this and joins the threads.
    void stop();

    // -- the high level: fork and join -----------------------------------------------------------

    /// The tokens a join waits on: how many of a group have been pushed and not finished, and
    /// the participant to wake when the last one finishes. Both live in one atomic word, so the
    /// finisher learns them in the one decrement that completes the group and does not touch the
    /// group again: the group may be on the waiting caller's stack and gone by the time it looks.
    class JoinGroup {
      public:
        JoinGroup()                             = default;
        JoinGroup(const JoinGroup &)            = delete;
        JoinGroup &operator=(const JoinGroup &) = delete;

        /// Return a completed group to zero for reuse by the activation's task arena. The caller
        /// has joined the group and no finisher can still name it.
        void reset() noexcept { state_.store(0, std::memory_order_release); }

      private:
        friend class WorkPool;
        static constexpr std::uint64_t kPendingMask = 0xffffffffull;
        static constexpr unsigned kWaiterShift      = 32;
        /// Low 32 bits: pushed through the group and not finished. High 32 bits: waiting
        /// participant id + 1, or zero when nobody is waiting.
        std::atomic<std::uint64_t> state_{0};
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
    /// One line on stderr, so a program's own output stays clean:
    /// `WORK_POOL_STATS pool=<label> threads=<n> forks=<n> selfPops=<n> stolen=<n>
    /// takeToStartNs=<n> joinWaitNs=<n> ownNs=<n> helpNs=<n> idleNs=<n>`.
    ///
    /// The fields are one reading of `stats()`, in its own words: `threads` is the number of
    /// participants the rows of `stats()` are for; `forks` is the tokens pushed, `selfPops` the
    /// tokens popped at the bottom by their own worker, `stolen` the tokens taken at the top by
    /// another worker, `takeToStartNs` the sum over taken tokens of "taken" to "started", and
    /// `joinWaitNs` the sum over joins of the nanoseconds they waited. `ownNs`, `helpNs` and
    /// `idleNs` are the nanosecond sums over the participants of the three time columns of
    /// `stats()`, so each divides by 1e6 into the sum of that column's milliseconds in a run's
    /// thread rows. The whole line covers the pool's window (`windowNs`), not the program: time a
    /// thread spent before it entered the pool is in no column.
    void printStats(const char *label = nullptr) const;

  private:
    struct Task;
    struct Worker;

    struct Counters {
        std::atomic<std::uint64_t> forks{0};
        std::atomic<std::uint64_t> selfPops{0};
        std::atomic<std::uint64_t> stolen{0};
        std::atomic<std::uint64_t> takeToStartNs{0};
        std::atomic<std::uint64_t> joinWaitNs{0};
    };

    unsigned threads_ = 1;
    unsigned started_ = 0;
    /// The steady-clock nanosecond the pool opened: the start of the window `stats()` reports.
    std::uint64_t openedAtNs_ = 0;

    std::vector<std::unique_ptr<WorkDeque>> queues_;
    std::vector<std::unique_ptr<Worker>> workers_;
    /// The queue a caller that is not a participant pushes to, and that anyone may steal from.
    std::unique_ptr<WorkDeque> outsideQueue_;

    // The parking. A thread that stops looking sets its own bit in `parked_` and waits on its own
    // word in its Worker (one atomic word and the system wait); a pusher that sees nobody
    // searching claims one bit and wakes that participant. The bitmap is the only shared state of
    // the hand-off other than `searching_` and the stop flag.
    std::unique_ptr<std::atomic<std::uint64_t>[]> parked_;
    unsigned parkedWords_ = 1;
    /// Threads currently looking for work. A push that finds this nonzero leaves its token to one
    /// of them; the last one to stop looking and find work wakes one parked participant.
    std::atomic<unsigned> searching_{0};
    std::atomic<bool> stopping_{false};

    /// Counters of a push or a join made by a thread that is not a participant. Participants keep
    /// their own in their Worker, on their own cache line.
    alignas(64) Counters outsideCounters_;

    /// The tasks `fork` made. A token that is never taken still has its task released here.
    mutable std::mutex taskMutex_;
    std::vector<std::unique_ptr<Task>> tasks_;
    std::atomic<unsigned> taskCount_{0};

    /// The threads, one per participant except the caller. Defined in the source: it owns a
    /// big-stack thread, which the header does not need to name.
    struct Thread;
    std::vector<std::unique_ptr<Thread>> thread_handles_;

    void pushToken(const WorkToken &token, JoinGroup *group);
    void finishGroup(void *group);
    void runWorker(Worker &worker);
    void runToken(const WorkToken &token, bool taken);
    static void runTask(void *task);

    Counters &countersFor(unsigned id) noexcept;
    /// Make `activity` the participant's current activity, folding the stretch it has spent in the
    /// one it was doing into that activity's column. Called by the participant's own thread only.
    void enterActivity(Worker &worker, unsigned activity);
    /// Record the participant thread's CPU time so far (a profile build only).
    static void sampleThreadCpu(Worker &worker);
    void parkSelf(unsigned id);
    void unparkSelf(unsigned id);
    void wakeThread(Worker &worker);
    void wakeSlot(unsigned id);
    void wakeOne();
    bool ensureJoinWaiter(JoinGroup &group, unsigned id);

    friend struct Worker;
};

/// The pool this thread is a worker of, or null. Set inside a worker thread only.
WorkPool *currentWorkPool() noexcept;

} // namespace camel::execute