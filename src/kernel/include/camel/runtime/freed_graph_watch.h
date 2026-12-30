// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Watches over the graphs a context frees (`FreedGraphWatch`): a cache keyed by a graph's
 * address hears that the address is about to be reused before it is.
 */

#pragma once

#include <atomic>
#include <mutex>
#include <vector>

namespace camel::runtime {

class GCGraph;
class GCGraphManager;

/// A watch over the graphs a context frees. A cache keyed by the address of a graph (its plan, its
/// cost, its offset) is wrong the moment the space hands that address to the next graph, so every
/// such cache holds one of these and drops what it kept for each graph it is told ended: the
/// manager's `freeGraph` is the one place a graph's memory is given back, and it tells every watch
/// before it does. The list of watches is the manager's, in one place, so a cache cannot be left
/// out of it by forgetting to register: it only has to hold the watch.
///
/// The notice is a record, not a call into the cache: `take()` gives the graphs freed since the
/// last call, and the cache drops its entries under its own lock when it next looks something up
/// (`pending()` is the cheap question that decides whether to take). A call into the cache from
/// the collector's sweep would meet whatever lock a parked worker holds.
class FreedGraphWatch {
  public:
    FreedGraphWatch(const FreedGraphWatch &)            = delete;
    FreedGraphWatch &operator=(const FreedGraphWatch &) = delete;
    ~FreedGraphWatch();

    /// Whether a graph was freed since the last `take`.
    bool pending() const { return pending_.load(std::memory_order_acquire); }
    /// The graphs freed since the last call, each once. They stay pending until `settled()`, which
    /// the cache calls once it has dropped what it kept for them.
    std::vector<const GCGraph *> take();
    void settled();

  private:
    friend class GCGraphManager;
    explicit FreedGraphWatch(GCGraphManager &manager) : manager_(&manager) {}
    void noteFreed(const GCGraph *graph);

    GCGraphManager *manager_;
    std::mutex mutex_;
    std::vector<const GCGraph *> freed_;
    std::atomic<bool> pending_{false};
};

} // namespace camel::runtime
