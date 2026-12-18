// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/arrival_table.h"

#include <chrono>
#include <vector>

namespace camel::execute {

namespace {
using SystemClock = std::chrono::system_clock;
} // namespace

double ArrivalTable::readClockLocked() const {
    if (virtual_) {
        return virtualNow_;
    }
    using namespace std::chrono;
    return duration_cast<duration<double>>(SystemClock::now().time_since_epoch()).count();
}

void ArrivalTable::ensureDriverLocked() {
    if (!driver_.joinable() && !stopping_) {
        // A run that ended left its driver stopped; the next real-time wait of the table (inside a
        // later run, or a direct API call) starts a fresh one.
        driverStop_ = false;
        driver_     = std::thread([this] { drive(); });
    }
}

double ArrivalTable::now() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return readClockLocked();
}

ArrivalTable::ArrivalTable() = default;

ArrivalTable::~ArrivalTable() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        // A waiter still asleep is the run ending under it: it is woken here so that no thread is
        // left sleeping on an entry of a table that is gone. Callback entries are dropped: a
        // scheduler that is going away has no continuation to hand them to.
        for (const auto &entry : waiting_) {
            if (entry->blocking) {
                entry->condition.notify_all();
            }
        }
        callbacks_.clear();
        wakeDriver_.notify_all();
    }
    if (driver_.joinable()) {
        driver_.join();
    }
    // A blocking `waitFor` is still using an entry of this table until it leaves; let it leave
    // before the table's storage goes. The destructor has already set `stopping_`, so it does.
    std::unique_lock<std::mutex> lock(mutex_);
    waitersGone_.wait(lock, [this] { return blockingWaiters_ == 0; });
}

std::size_t ArrivalTable::held() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return waiting_.size();
}

ArrivalTable::Stats ArrivalTable::stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return Stats{waitsHeld_, arrivals_};
}

void ArrivalTable::dropCallbackEntriesLocked() {
    for (auto it = waiting_.begin(); it != waiting_.end();) {
        if ((*it)->blocking) {
            ++it;
        } else {
            it = waiting_.erase(it);
        }
    }
    callbacks_.clear();
}

void ArrivalTable::cancelAllLocked() {
    const double moment = readClockLocked();
    for (const auto &entry : waiting_) {
        if (entry->blocking) {
            // Answer a still-sleeping `waitFor` with the moment the run ended instead of its
            // deadline, so it leaves; it is a cancellation, not an arrival, and the stats do not
            // count it.
            entry->arrival = moment;
            entry->taken   = true;
            entry->condition.notify_all();
        }
    }
    waiting_.clear();
    callbacks_.clear();
}

void ArrivalTable::takeEntryLocked(const std::shared_ptr<Entry> &entry, double arrival) {
    entry->arrival = arrival;
    entry->taken   = true;
    if (entry->id != kNoWait) {
        callbacks_.erase(entry->id);
    }
    ++arrivals_;
}

double ArrivalTable::waitFor(double deadline) {
    std::unique_lock<std::mutex> lock(mutex_);
    const double current = readClockLocked();
    if (!(deadline > current)) {
        // The clock is already there, so the wait is over before it is held. A deadline that is
        // not a number is refused where the wait is declared, not here.
        return current;
    }
    if (virtual_) {
        // A sequential back end has no runnable node to overlap with: the run's clock can move to
        // the deadline now. The arrival is the deadline, never earlier and never later.
        virtualNow_ = deadline;
        ++waitsHeld_;
        ++arrivals_;
        return deadline;
    }
    if (stopping_) {
        return current;
    }

    ensureDriverLocked();
    auto entry      = std::make_shared<Entry>();
    entry->deadline = deadline;
    entry->blocking = true;

    ++waitsHeld_;
    ++blockingWaiters_;
    // Earliest deadline first: the driver only ever looks at the front.
    auto at = waiting_.begin();
    while (at != waiting_.end() && (*at)->deadline <= deadline) {
        ++at;
    }
    waiting_.insert(at, entry);
    wakeDriver_.notify_all();

    entry->condition.wait(lock, [this, &entry] { return entry->taken || stopping_; });
    double answer = 0.0;
    if (entry->taken) {
        answer = entry->arrival;
    } else {
        waiting_.remove(entry);
        answer = readClockLocked();
    }
    --blockingWaiters_;
    waitersGone_.notify_all();
    return answer;
}

ArrivalTable::WaitId ArrivalTable::registerWait(double deadline, ArrivalCallback onArrival) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (stopping_) {
        return kNoWait;
    }
    const double current = readClockLocked();
    if (!(deadline > current)) {
        // Due already: answer the callback with the current moment, but never from inside the
        // table's lock. The caller must tolerate the callback running before this returns; a
        // scheduler that has state to publish before the wait does that before registering.
        const WaitId id = nextId_++;
        ++waitsHeld_;
        ++arrivals_;
        lock.unlock();
        if (onArrival) {
            onArrival(current);
        }
        return id;
    }

    auto entry       = std::make_shared<Entry>();
    entry->deadline  = deadline;
    entry->blocking  = false;
    entry->id        = nextId_++;
    entry->onArrival = std::move(onArrival);
    if (!virtual_) {
        ensureDriverLocked();
    }

    ++waitsHeld_;
    callbacks_.emplace(entry->id, entry);
    auto at = waiting_.begin();
    while (at != waiting_.end() && (*at)->deadline <= deadline) {
        ++at;
    }
    waiting_.insert(at, entry);
    wakeDriver_.notify_all();
    return entry->id;
}

void ArrivalTable::forget(WaitId id) {
    if (id == kNoWait) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = callbacks_.find(id);
    if (found == callbacks_.end()) {
        // The arrival won the lock, or this id was already forgotten: nothing to do.
        return;
    }
    const std::shared_ptr<Entry> entry = found->second;
    callbacks_.erase(found);
    waiting_.remove(entry);
}

std::size_t ArrivalTable::advanceVirtualClock() {
    std::vector<std::shared_ptr<Entry>> due;
    double arrival = 0.0;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!virtual_ || waiting_.empty()) {
            return 0;
        }
        arrival = waiting_.front()->deadline;
        if (arrival < virtualNow_) {
            arrival = virtualNow_;
        }
        virtualNow_ = arrival;
        while (!waiting_.empty() && waiting_.front()->deadline <= arrival) {
            std::shared_ptr<Entry> entry = waiting_.front();
            waiting_.pop_front();
            takeEntryLocked(entry, arrival);
            due.push_back(std::move(entry));
        }
    }
    for (const auto &entry : due) {
        if (entry->blocking) {
            entry->condition.notify_all();
        } else if (entry->onArrival) {
            entry->onArrival(arrival);
        }
    }
    return due.size();
}

void ArrivalTable::beginRun(bool virtualClock) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (runDepth_++ > 0) {
        // A nested pass execution (the bytecode interpreter's node VM fallback, for one) runs
        // inside the clock its caller set, not under a new one.
        return;
    }
    virtual_    = virtualClock;
    virtualNow_ = 0.0;
    dropCallbackEntriesLocked();
    wakeDriver_.notify_all();
}

void ArrivalTable::endRun() {
    std::thread driverToJoin;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (runDepth_ <= 0) {
            return;
        }
        if (--runDepth_ > 0) {
            return;
        }
        // Stop the timer thread before the run's waits are dropped: it may be invoking a callback
        // outside the lock, and the run it belongs to is over. Joining it here is what makes "run
        // end stops the driver" true; a later run starts a new one.
        driverStop_ = true;
        wakeDriver_.notify_all();
        driverToJoin = std::move(driver_);
    }
    if (driverToJoin.joinable()) {
        driverToJoin.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    virtual_    = false;
    virtualNow_ = 0.0;
    cancelAllLocked();
    wakeDriver_.notify_all();
}

void ArrivalTable::drive() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_ && !driverStop_) {
        if (virtual_) {
            // The run's scheduler owns the virtual clock; until real time is restored there is no
            // real-time deadline to wait for.
            wakeDriver_.wait(lock);
            continue;
        }
        if (waiting_.empty()) {
            wakeDriver_.wait(lock);
            continue;
        }
        const std::shared_ptr<Entry> next = waiting_.front();
        const double current              = readClockLocked();
        if (current < next->deadline) {
            // A wait whose deadline is earlier than this one wakes the driver inside this sleep,
            // and the loop starts again from the new front.
            wakeDriver_.wait_for(lock, std::chrono::duration<double>(next->deadline - current));
            continue;
        }
        // Everything due is taken on one reading of the clock: waits that were both due when the
        // driver looked end on the same arrival.
        const double arrival = current;
        std::vector<std::shared_ptr<Entry>> due;
        while (!waiting_.empty() && waiting_.front()->deadline <= arrival) {
            std::shared_ptr<Entry> entry = waiting_.front();
            waiting_.pop_front();
            takeEntryLocked(entry, arrival);
            due.push_back(std::move(entry));
        }
        lock.unlock();
        for (const auto &entry : due) {
            if (entry->blocking) {
                entry->condition.notify_all();
            } else if (entry->onArrival) {
                entry->onArrival(arrival);
            }
        }
        lock.lock();
    }
}

ClockRunScope::ClockRunScope(ArrivalTable &table, bool virtualClock) : table_(table) {
    table_.beginRun(virtualClock);
}

ClockRunScope::~ClockRunScope() { table_.endRun(); }

} // namespace camel::execute