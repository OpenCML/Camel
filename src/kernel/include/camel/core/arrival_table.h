// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace camel::execute {

/// The moments the runtime waits for (design principles 3.3, "a wait is the clock's arrival").
///
/// A wait is an entry here, not a delay its caller arranges for itself. A synchronous back end
/// hands the moment to `waitFor` and sleeps on the entry; a scheduler that can stop a node at a
/// wait uses `registerWait`, gets a stable `WaitId`, and is told at the arrival. One driver thread
/// sleeps until the earliest deadline in real time; in virtual time the run's scheduler advances
/// the clock (`advanceVirtualClock`) only when it has no runnable work. A due entry is taken on
/// one reading of the clock, so it is never earlier than the deadline and waits that overlap share
/// the arrival that ends them.
///
/// One table belongs to one `Context`, the run's clock with it: two contexts in a process have
/// two tables and neither sees the other's waits, and a context's table is destroyed with it, as
/// its frame activities are. A run's clock mode is set and reset around the run by
/// `ClockRunScope`. One context runs one program at a time; two threads waiting on the same
/// context's table are not a supported use of the clock, though each wait is a value of its own.
class ArrivalTable {
  public:
    using WaitId                    = std::uint64_t;
    using ArrivalCallback           = std::function<void(double)>;
    static constexpr WaitId kNoWait = 0;

    /// Waits until the clock reaches `deadline` -- seconds since the epoch, the unit `now()` reads
    /// -- and answers the moment it had when the wait ended. A deadline already behind the clock
    /// answers the current moment at once: the promise is only that the answer is not earlier.
    /// In a virtual-clock run this is the sequential back end's wait: no other runnable node can
    /// exist on that thread, so the run's clock advances to the deadline at once.
    double waitFor(double deadline);

    /// Registers a wait for a scheduler that stops the node instead of blocking its worker.
    /// Returns a fresh `WaitId` (never reused; `kNoWait` when the table is stopping). For a
    /// deadline still ahead it stores the entry and calls `onArrival(arrival)` once when the
    /// table takes it, on the driver thread (real time) or on the thread calling
    /// `advanceVirtualClock` (virtual time). The callback must not block; it records the arrival
    /// and makes the continuation runnable. A deadline already behind the clock calls the callback
    /// with the current moment before this returns. `forget` after that is a no-op.
    WaitId registerWait(double deadline, ArrivalCallback onArrival);

    /// Removes the entry `id` if it has not been taken. A forgotten wait is never called back,
    /// writes no result, and its successors never become ready. Once the table has taken the
    /// entry (the arrival won), forget is a no-op. Linearized with the arrival under the table's
    /// lock.
    void forget(WaitId id);

    /// How many waits are held now.
    std::size_t held() const;

    /// Waits held and arrivals taken so far: the reading a test uses to see that a wait really
    /// went through the table and not around it.
    struct Stats {
        std::uint64_t waitsHeld = 0;
        std::uint64_t arrivals  = 0;
    };
    Stats stats() const;

    /// The run's clock, the one source both `now()` and every wait read. Seconds since the epoch
    /// in real time; the virtual clock's value in a virtual-clock run.
    double now() const;

    /// In a virtual-clock run, moves the clock to the earliest held deadline and takes every entry
    /// due at that reading. Returns how many entries were taken (callback entries); zero when no
    /// wait is held. The scheduler calls this only when it has no runnable node left; it must not
    /// be called from a callback.
    std::size_t advanceVirtualClock();

    /// A run's clock mode: `virtualClock` false for real time, true for a virtual clock starting
    /// at `0.0`. `beginRun` resets stale callback entries; `endRun` clears entries still held and
    /// returns to real time. Both are idempotent per nested run on one thread (a back end that
    /// falls back to another pass keeps the outer run's clock).
    void beginRun(bool virtualClock);
    void endRun();

    /// A table is one Context's: two contexts in one process have two clocks and two sets of
    /// waits, each destroyed with its Context. The constructor starts no thread; the real-time
    /// driver is started by the first wait that needs it.
    ArrivalTable();
    ~ArrivalTable();

    ArrivalTable(const ArrivalTable &)            = delete;
    ArrivalTable &operator=(const ArrivalTable &) = delete;

  private:
    /// One wait: its deadline, the arrival once taken, and (for `waitFor`) the condition its caller
    /// sleeps on. `blocking` entries have no id and no callback.
    struct Entry {
        double deadline = 0.0;
        double arrival  = 0.0;
        bool taken      = false;
        bool blocking   = true;
        WaitId id       = kNoWait;
        ArrivalCallback onArrival;
        std::condition_variable condition;
    };

    /// The loop of the driver thread: sleep to the earliest real-time deadline, take what is due,
    /// answer the waiters and callbacks. In a virtual-clock run it only waits for a mode change.
    void drive();

    void ensureDriverLocked();
    double readClockLocked() const;
    void dropCallbackEntriesLocked();
    /// Ends every wait a run still holds: callbacks are dropped, blocking waiters are answered with
    /// the moment the run ended and woken, so no thread is left asleep on the table. Used by run
    /// end and Context destruction.
    void cancelAllLocked();
    void takeEntryLocked(const std::shared_ptr<Entry> &entry, double arrival);

    mutable std::mutex mutex_;
    std::condition_variable wakeDriver_;
    /// Real-time waiters that have not yet left `waitFor`; the destructor waits for them before it
    /// lets the table go.
    std::condition_variable waitersGone_;
    /// The waits held, earliest deadline first.
    std::list<std::shared_ptr<Entry>> waiting_;
    /// Callback waits by id while they are held.
    std::unordered_map<WaitId, std::shared_ptr<Entry>> callbacks_;
    std::thread driver_;
    bool stopping_ = false;
    /// Set by the outermost run's end so the driver thread leaves; the table stays reusable and a
    /// later run starts a fresh driver.
    bool driverStop_             = false;
    bool virtual_                = false;
    double virtualNow_           = 0.0;
    WaitId nextId_               = 1;
    std::size_t blockingWaiters_ = 0;
    int runDepth_                = 0;
    std::uint64_t waitsHeld_     = 0;
    std::uint64_t arrivals_      = 0;
};

/// Sets one table's run clock mode for the lifetime of the object and restores real time at the
/// end. Nested scopes over the same table share the outermost run's mode: a scheduler that hands a
/// graph to another pass does not restart the clock it was given (that pass reads the same
/// Context's table).
class ClockRunScope {
  public:
    ClockRunScope(ArrivalTable &table, bool virtualClock);
    ~ClockRunScope();
    ClockRunScope(const ClockRunScope &)            = delete;
    ClockRunScope &operator=(const ClockRunScope &) = delete;

  private:
    ArrivalTable &table_;
};

} // namespace camel::execute