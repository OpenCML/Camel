// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "resident_stream.h"

#include "handoff.h"

#include "camel/core/error/runtime.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace camel::execute {

namespace {

bool producerMayRunFirst(const ::Stream &recipe) {
    const camel::runtime::Program *program = recipe.program();
    if (program == nullptr) {
        return false;
    }
    const auto *graph = program->graph(recipe.graphId());
    if (graph == nullptr) {
        return false;
    }
    const auto heldPlan = graph->execPlan();
    if (!heldPlan || recipe.construct() >= heldPlan->loops.size()) {
        return false;
    }
    return heldPlan->loops[recipe.construct()].producerMayRunFirst;
}

std::unique_ptr<camel::core::exec::StreamActivity>
wrapProducer(const ::Stream &recipe, std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    ResidentStreamPrefetcher *prefetcher = residentStreamPrefetcher();
    if (prefetcher != nullptr && prefetcher->sharesProducer(recipe)) {
        std::unique_ptr<camel::core::exec::StreamActivity> shared =
            prefetcher->openSharedProducer(recipe, std::move(activity));
        GUARD(shared != nullptr, "A sharing prefetcher opens the producer it offers to share.");
        return shared;
    }
    auto segment = std::make_shared<ResidentStreamSegment>(
        std::move(activity),
        recipe.elemType(),
        producerMayRunFirst(recipe),
        prefetcher);
    return std::make_unique<ResidentStreamActivity>(std::move(segment), &recipe);
}

void runSegmentBatch(void *raw) { static_cast<ResidentStreamSegment *>(raw)->produceBatch(); }

/// Gives a worker the same producer-segment wrapper and prefetcher the run's thread has, so a
/// stream a prefetched producer opens is a segment of the same run as well.
struct WorkerThreadScope {
    ProducerActivityWrapper previousWrapper;
    ResidentStreamPrefetcher *previousPrefetcher;

    explicit WorkerThreadScope(ResidentStreamScope *scope)
        : previousWrapper(producerActivityWrapper()),
          previousPrefetcher(residentStreamPrefetcher()) {
        setProducerActivityWrapper(&wrapProducer);
        setResidentStreamPrefetcher(scope);
    }
    ~WorkerThreadScope() {
        setProducerActivityWrapper(previousWrapper);
        setResidentStreamPrefetcher(previousPrefetcher);
    }
};

/// Waits for a prefetch group outside the consumer's collector region, as a chain join does: the
/// consumer may be stopped by a collection while it waits, and the tokens it helps run under their
/// own regions. The region is entered again on every exit.
void joinWithRegionLeft(BytecodeHandoff *handoff, WorkPool *pool, WorkPool::JoinGroup &group) {
    GcRegion *region = handoff != nullptr ? BytecodeHandoff::currentRegion() : nullptr;
    if (region != nullptr) {
        region->leave();
    }
    struct Enter {
        GcRegion *region;
        ~Enter() {
            if (region != nullptr) {
                region->enter();
            }
        }
    } enter{region};
    pool->join(group, /*helpOwn=*/false);
}

} // namespace

struct ResidentStreamScope::PrefetchJob {
    ResidentStreamScope *scope = nullptr;
    std::shared_ptr<ResidentStreamSegment> segment;
    camel::execute::WorkPool::JoinGroup group;
    std::atomic<bool> finished{false};
    /// One thread is enough to join a group and retire the job; a shared segment can have several
    /// consumers waiting for the same batch.
    std::atomic<bool> joining{false};
    uint32_t faultDepth = 0;
};

ResidentStreamScope::ResidentStreamScope()
    : previous_(producerActivityWrapper()), previousPrefetcher_(residentStreamPrefetcher()) {
    setProducerActivityWrapper(&wrapProducer);
    setResidentStreamPrefetcher(this);
}

ResidentStreamScope::~ResidentStreamScope() {
    setProducerActivityWrapper(previous_);
    setResidentStreamPrefetcher(previousPrefetcher_);
    {
        std::lock_guard<std::mutex> lock(sharedMutex_);
        shared_.clear();
    }
    std::lock_guard<std::mutex> lock(jobsMutex_);
    jobs_.clear();
}

void ResidentStreamScope::attach(BytecodeHandoff *handoff, WorkPool *pool) {
    handoff_ = handoff;
    pool_    = pool;
    if (handoff_ != nullptr) {
        handoff_->setStreamThreadRuntime(&wrapProducer, this);
    }
}

bool ResidentStreamScope::available() const { return handoff_ != nullptr && pool_ != nullptr; }

bool ResidentStreamScope::sharesProducer(const ::Stream &recipe) const {
    return recipe.isRegion() && producerMayRunFirst(recipe);
}

std::unique_ptr<camel::core::exec::StreamActivity> ResidentStreamScope::openSharedProducer(
    const ::Stream &recipe, std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    std::shared_ptr<ResidentStreamSegment> segment;
    std::shared_ptr<ResidentStreamReader> reader;
    bool attached = false;
    {
        std::lock_guard<std::mutex> lock(sharedMutex_);
        auto found = shared_.find(&recipe);
        if (found != shared_.end()) {
            const std::shared_ptr<ResidentStreamSegment> existing = found->second.lock();
            if (existing != nullptr) {
                reader = existing->openReader();
            }
            if (reader != nullptr) {
                segment  = existing;
                attached = true;
            }
        }
        if (segment == nullptr) {
            segment = std::make_shared<ResidentStreamSegment>(
                std::move(activity),
                recipe.elemType(),
                true,
                this,
                true);
            reader           = segment->openReader();
            shared_[&recipe] = segment;
            GUARD(reader != nullptr, "A fresh shared producer opens its first reader.");
        }
    }
    if (attached) {
        recordSharedAttach();
    }
    return std::make_unique<ResidentStreamActivity>(std::move(segment), &recipe, std::move(reader));
}

void ResidentStreamScope::forgetSharedProducer(const ::Stream &recipe) {
    std::lock_guard<std::mutex> lock(sharedMutex_);
    auto found = shared_.find(&recipe);
    if (found == shared_.end()) {
        return;
    }
    const std::shared_ptr<ResidentStreamSegment> segment = found->second.lock();
    if (segment == nullptr || !segment->isOpen()) {
        shared_.erase(found);
    }
}

void ResidentStreamScope::recordProducerElement() { ++producerElements_; }

void ResidentStreamScope::recordSharedAttach() { ++sharedAttaches_; }

void ResidentStreamScope::recordSharedDetach() { ++sharedDetaches_; }

void ResidentStreamScope::runJob(void *raw) {
    auto *job = static_cast<PrefetchJob *>(raw);
    job->scope->runPrefetch(*job);
    job->finished.store(true, std::memory_order_release);
}

void ResidentStreamScope::runPrefetch(PrefetchJob &job) {
    WorkerThreadScope threadScope(this);
    try {
        handoff_->runStreamWork(&runSegmentBatch, job.segment.get(), job.faultDepth);
    } catch (...) {
        job.segment->fail(std::current_exception());
    }
}

void ResidentStreamScope::schedule(const std::shared_ptr<ResidentStreamSegment> &segment) {
    if (!available() || segment == nullptr) {
        return;
    }
    // A finished batch leaves its job in the active list until its join group is complete; the
    // next request for the same segment retires it first, so a stream that keeps prefetching has
    // at most one job in the list and no finished job is destroyed while the pool still owns its
    // group.
    std::shared_ptr<PrefetchJob> previous;
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        for (const std::shared_ptr<PrefetchJob> &candidate : jobs_) {
            if (candidate->segment == segment) {
                previous = candidate;
                break;
            }
        }
    }
    if (previous != nullptr) {
        if (!previous->finished.load(std::memory_order_acquire)) {
            return;
        }
        bool expected = false;
        if (!previous->joining.compare_exchange_strong(expected, true)) {
            return;
        }
        joinWithRegionLeft(handoff_, pool_, previous->group);
        std::lock_guard<std::mutex> lock(jobsMutex_);
        jobs_.erase(std::remove(jobs_.begin(), jobs_.end(), previous), jobs_.end());
    }
    if (!segment->beginPrefetch()) {
        return;
    }
    auto job        = std::make_shared<PrefetchJob>();
    job->scope      = this;
    job->segment    = segment;
    job->faultDepth = camel::core::error::faultIsolationDepth();

    WorkToken token;
    token.payload = job.get();
    token.run     = &ResidentStreamScope::runJob;
    std::lock_guard<std::mutex> lock(jobsMutex_);
    jobs_.push_back(job);
    pool_->push(token, job->group);
}

void ResidentStreamScope::waitForBatch(const std::shared_ptr<ResidentStreamSegment> &segment) {
    std::shared_ptr<PrefetchJob> job;
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        for (const std::shared_ptr<PrefetchJob> &candidate : jobs_) {
            if (candidate->segment == segment) {
                job = candidate;
                break;
            }
        }
    }
    if (!job || pool_ == nullptr) {
        return;
    }
    bool expected = false;
    if (!job->joining.compare_exchange_strong(expected, true)) {
        // Another consumer of the same segment is already joining this batch and will retire it.
        return;
    }
    // The consumer helps other queues while it waits, but never runs its own prefetch token: the
    // token runs on the producer's own thread (an idle worker), not nested inside the consumer's
    // pull on the same interpreter pass. `helpOwn = false` is the pool's fanout_all reading. The
    // wait is outside the collector region, so a collection can stop this thread while it waits.
    joinWithRegionLeft(handoff_, pool_, job->group);
    std::lock_guard<std::mutex> lock(jobsMutex_);
    jobs_.erase(std::remove(jobs_.begin(), jobs_.end(), job), jobs_.end());
}

} // namespace camel::execute
