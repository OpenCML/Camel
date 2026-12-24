// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/execute/stream_runtime.h"

#include <memory>
#include <mutex>
#include <vector>

namespace camel::execute {
class WorkPool;
}

class BytecodeHandoff;

namespace camel::execute {

/// Installs this thread's producer-segment wrapper for the duration of a prl run, and restores
/// the wrapper the thread had before. A stream producer opened by the bytecode run is then a
/// `ResidentStreamActivity`: the producer's rounds are a segment and the consumer's pulls pass
/// through the segment's bounded queue.
///
/// At P > 1 the scope is also the run's prefetcher: a segment whose producer may run before it is
/// asked puts one mark in the same work pool as the fork tokens. An idle worker takes the mark,
/// produces at most the queue bound into the segment and stops; the consumer waits for that batch
/// only when the queue is empty, and helps the pool while it waits.
class ResidentStreamScope final : public ResidentStreamPrefetcher {
  public:
    ResidentStreamScope();
    ~ResidentStreamScope() override;

    ResidentStreamScope(const ResidentStreamScope &)            = delete;
    ResidentStreamScope &operator=(const ResidentStreamScope &) = delete;

    /// Gives the scope the run's bytecode interpreters and the pool the prefetch marks share with
    /// the fork tokens. Without a pool (P = 1) no mark is ever put; the scope still wraps segments
    /// so the pull path is the same one.
    void attach(BytecodeHandoff *handoff, WorkPool *pool);

    bool available() const override;
    void schedule(const std::shared_ptr<ResidentStreamSegment> &segment) override;
    void waitForBatch(const std::shared_ptr<ResidentStreamSegment> &segment) override;

  private:
    struct PrefetchJob;

    static void runJob(void *raw);
    void runPrefetch(PrefetchJob &job);

    ProducerActivityWrapper previous_             = nullptr;
    ResidentStreamPrefetcher *previousPrefetcher_ = nullptr;
    BytecodeHandoff *handoff_                     = nullptr;
    WorkPool *pool_                               = nullptr;
    std::mutex jobsMutex_;
    std::vector<std::shared_ptr<PrefetchJob>> jobs_;
};

} // namespace camel::execute