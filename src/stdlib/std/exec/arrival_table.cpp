// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/arrival_table.h"

#include <chrono>

namespace camel::execute {

namespace {
using SystemClock = std::chrono::system_clock;
}

double ArrivalTable::clockNow() {
    using namespace std::chrono;
    return duration_cast<duration<double>>(SystemClock::now().time_since_epoch()).count();
}

ArrivalTable &ArrivalTable::instance() {
    static ArrivalTable table;
    return table;
}

ArrivalTable::ArrivalTable() : driver_([this] { drive(); }) {}

ArrivalTable::~ArrivalTable() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        // A waiter still asleep is the run ending under it: it is woken here so that no thread is
        // left sleeping on an entry of a table that is gone.
        for (Entry *entry : waiting_) {
            entry->condition.notify_all();
        }
    }
    wakeDriver_.notify_all();
    if (driver_.joinable()) {
        driver_.join();
    }
}

std::size_t ArrivalTable::held() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return waiting_.size();
}

ArrivalTable::Stats ArrivalTable::stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return Stats{waitsHeld_, arrivals_};
}

double ArrivalTable::waitFor(double deadline) {
    if (!(deadline > clockNow())) {
        // The clock is already there, so the wait is over before it is held. A deadline that is
        // not a number is refused where the wait is declared, not here.
        return clockNow();
    }

    Entry entry;
    entry.deadline = deadline;

    std::unique_lock<std::mutex> lock(mutex_);
    if (stopping_) {
        return clockNow();
    }
    ++waitsHeld_;
    // Earliest deadline first: the driver only ever looks at the front.
    auto at = waiting_.begin();
    while (at != waiting_.end() && (**at).deadline <= deadline) {
        ++at;
    }
    waiting_.insert(at, &entry);
    wakeDriver_.notify_all();

    entry.condition.wait(lock, [this, &entry] { return entry.taken || stopping_; });
    if (entry.taken) {
        return entry.arrival;
    }
    waiting_.remove(&entry);
    return clockNow();
}

void ArrivalTable::drive() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
        if (waiting_.empty()) {
            wakeDriver_.wait(lock);
            continue;
        }
        Entry *next      = waiting_.front();
        const double now = clockNow();
        if (now < next->deadline) {
            // A wait whose deadline is earlier than this one wakes the driver inside this sleep,
            // and the loop starts again from the new front.
            wakeDriver_.wait_for(lock, std::chrono::duration<double>(next->deadline - now));
            continue;
        }
        // Everything due is taken on one reading of the clock: waits that were both due when the
        // driver looked end on the same arrival.
        const double arrival = now;
        while (!waiting_.empty() && waiting_.front()->deadline <= arrival) {
            Entry *due = waiting_.front();
            waiting_.pop_front();
            due->arrival = arrival;
            due->taken   = true;
            ++arrivals_;
            due->condition.notify_all();
        }
    }
}

} // namespace camel::execute