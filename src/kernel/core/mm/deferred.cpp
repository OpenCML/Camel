// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm/deferred.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace camel::core::mm {

namespace {

struct Entry {
    DeferredRelease release = nullptr;
    void *context           = nullptr;
};

struct Queue {
    std::mutex mutex;
    std::vector<Entry> entries;
    std::atomic<bool> pending{false};
    std::atomic<uint64_t> queued{0}; // releases ever put on the queue
    std::atomic<uint64_t> ran{0};    // releases the queue has run
};

// Leaked on purpose: finalizers may run while static objects are being destroyed.
Queue &queue() {
    static auto *value = new Queue();
    return *value;
}

} // namespace

void deferRelease(DeferredRelease release, void *context) noexcept {
    if (!release) {
        return;
    }
    Queue &q = queue();
    try {
        std::lock_guard<std::mutex> lock(q.mutex);
        q.entries.push_back(Entry{release, context});
        q.pending.store(true, std::memory_order_release);
        q.queued.fetch_add(1, std::memory_order_relaxed);
    } catch (...) {
        // No memory for the queue entry: release in place rather than leak. It counts as queued
        // and run together, so the difference the report prints stays what the queue holds.
        q.queued.fetch_add(1, std::memory_order_relaxed);
        q.ran.fetch_add(1, std::memory_order_relaxed);
        release(context);
    }
}

bool deferredReleasePending() noexcept {
    return queue().pending.load(std::memory_order_acquire);
}

size_t deferredReleaseQueued() noexcept { return queue().queued.load(std::memory_order_relaxed); }

size_t deferredReleaseRan() noexcept { return queue().ran.load(std::memory_order_relaxed); }

size_t deferredReleasePendingCount() noexcept {
    Queue &q              = queue();
    const uint64_t queued = q.queued.load(std::memory_order_relaxed);
    const uint64_t ran    = q.ran.load(std::memory_order_relaxed);
    return queued > ran ? static_cast<size_t>(queued - ran) : 0;
}

size_t runDeferredReleases() noexcept {
    Queue &q = queue();
    if (!q.pending.load(std::memory_order_acquire)) {
        return 0;
    }
    std::vector<Entry> entries;
    {
        std::lock_guard<std::mutex> lock(q.mutex);
        entries.swap(q.entries);
        q.pending.store(false, std::memory_order_release);
    }
    for (const Entry &entry : entries) {
        entry.release(entry.context);
    }
    q.ran.fetch_add(entries.size(), std::memory_order_relaxed);
    return entries.size();
}

} // namespace camel::core::mm