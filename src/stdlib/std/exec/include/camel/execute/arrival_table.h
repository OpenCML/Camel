// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <thread>

namespace camel::execute {

/// The moments the runtime waits for (design principles 3.3, "a wait is the clock's arrival").
///
/// A wait is an entry here, not a delay its caller arranges for itself: the caller hands the
/// moment it waits for to the table and sleeps on its own entry, and one driver thread sleeps
/// until the earliest deadline and takes every entry that has come due. The moment a caller is
/// answered with is the reading the driver took when it took the entry, so it is never earlier
/// than the deadline asked for and is later by however long the driver was scheduled late.
///
/// An entry that has not come due occupies no execution unit: it is a value in the table and the
/// waiting thread is asleep on it, so nothing polls and nothing spins between the ask and the
/// arrival. Entries due at the same moment are taken on one reading of the clock, so waits that
/// overlap share the arrival that ends them.
class ArrivalTable {
  public:
    /// Waits until the clock reaches `deadline` -- seconds since the epoch, the unit `now()` reads
    /// -- and answers the moment it had when the wait ended. A deadline already behind the clock
    /// answers the current moment at once: the promise is only that the answer is not earlier.
    double waitFor(double deadline);

    /// How many waits are held now.
    std::size_t held() const;

    /// Waits held and arrivals taken so far: the reading a test uses to see that a wait really
    /// went through the table and not around it.
    struct Stats {
        std::uint64_t waitsHeld = 0;
        std::uint64_t arrivals  = 0;
    };
    Stats stats() const;

    /// The one table of this process: a wait is a fact about the clock, and the clock is the
    /// process's.
    static ArrivalTable &instance();

    ArrivalTable(const ArrivalTable &)            = delete;
    ArrivalTable &operator=(const ArrivalTable &) = delete;

  private:
    /// One wait: its deadline, the arrival once taken, and the condition its caller sleeps on.
    struct Entry {
        double deadline = 0.0;
        double arrival  = 0.0;
        bool taken      = false;
        std::condition_variable condition;
    };

    ArrivalTable();
    ~ArrivalTable();

    /// The loop of the driver thread: sleep to the earliest deadline, take what is due, answer the
    /// waiters.
    void drive();

    static double clockNow();

    mutable std::mutex mutex_;
    std::condition_variable wakeDriver_;
    /// The waits held, earliest deadline first.
    std::list<Entry *> waiting_;
    std::thread driver_;
    bool stopping_           = false;
    std::uint64_t waitsHeld_ = 0;
    std::uint64_t arrivals_  = 0;
};

} // namespace camel::execute