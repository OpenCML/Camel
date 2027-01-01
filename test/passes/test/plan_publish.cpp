// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The publication of a version's plan is one step: a reader that asks for the plan of a version
 * whose environment-table generation has moved either sees the plan made for the new generation
 * or waits until it is there. This pass puts a reader beside the filling thread while that thread
 * stands in the publication and prints what the reader did:
 *
 *   PLANPUBLISH reader-early=<0|1> reader-asked=<0|1> writer-asked=<0|1> same-plan=<0|1>
 *
 * `reader-early=1` is the defect: the reader answered while the filling thread was still inside
 * the publication, so the record it read paired the plan of the old generation with the
 * generation that had just moved. `writer-asked=1` is the fill the move asks for; `reader-asked=0`
 * is the reader taking a plan without filling one; `same-plan=1` says the reader's answer is the
 * plan the filling thread published.
 *
 * The move is `noteEnvironmentTablesChanged`, what a commit that installs new tables calls: the
 * tables themselves do not change here (the plan's content stays the same), and what the pass
 * reads is the publication window itself. The filling thread is stopped by the observer the kernel
 * leaves for tests (`setExecPlanPublishObserverForTest`, camel/runtime/exec_plan.h); the reader is
 * a thread of the test's own, the way `std::prl`'s frames ask from several threads.
 */

#include "camel/passes/test/plan_publish.h"

#include "camel/core/frame_layout.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <atomic>
#include <chrono>
#include <ostream>
#include <thread>

namespace {

using namespace camel::runtime;

/// How long a reader that is already running gets to answer while the filling thread stands in
/// the publication. A reader that answers without waiting answers well inside this; a reader that
/// waits for the filling thread's lock waits past it.
constexpr std::chrono::milliseconds kReaderWindow{750};
/// How long the pass waits for the filling thread to reach the publication and for the reader to
/// run. The filling thread holds the layout's fill lock while it stands there, so nothing else
/// can make progress before the pass releases it.
constexpr std::chrono::milliseconds kReachWindow{5000};

std::atomic<bool> publicationPaused{false};
std::atomic<bool> publicationReleased{false};

void standInPublication() {
    publicationPaused.store(true, std::memory_order_release);
    while (!publicationReleased.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
}

bool waitUntil(const std::atomic<bool> &flag, std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!flag.load(std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

/// The (single) test's observer stays set only while the pass runs, whatever the outcome.
struct PublicationObserver {
    PublicationObserver() {
        publicationPaused.store(false, std::memory_order_release);
        publicationReleased.store(false, std::memory_order_release);
        setExecPlanPublishObserverForTest(&standInPublication);
    }
    ~PublicationObserver() { setExecPlanPublishObserverForTest(nullptr); }
    PublicationObserver(const PublicationObserver &)            = delete;
    PublicationObserver &operator=(const PublicationObserver &) = delete;
};

} // namespace

const Function *PlanPublishTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    const auto missing = [&](const char *why) {
        os << "PLANPUBLISH MISSING " << why << "\n";
        return passResultFunction(program);
    };
    if (program == nullptr) {
        return missing("no program");
    }
    GCGraph *step = nullptr;
    for (auto *graph : program->graphs()) {
        if (graph != nullptr && graph->name() == "step" && graph->frameLayout() != nullptr) {
            step = graph;
            break;
        }
    }
    if (step == nullptr) {
        return missing("no step graph with a frame layout");
    }
    const FrameLayout &layout = *step->frameLayout();

    // The record of the version before the move, filled here: the filling thread below is the
    // first ask of the moved generation.
    bool firstAsked          = false;
    (void)execPlanAtVersion(layout, &firstAsked);

    // A commit installed new tables: the generation the version's plan was read under is now
    // behind, and the plan has to be read again.
    noteEnvironmentTablesChanged();

    PublicationObserver observer;

    bool writerAsked      = false;
    const ExecPlan *writerPlan = nullptr;
    std::thread writer([&] { writerPlan = &execPlanAtVersion(layout, &writerAsked); });
    if (!waitUntil(publicationPaused, kReachWindow)) {
        publicationReleased.store(true, std::memory_order_release);
        writer.join();
        return missing("the filling thread never reached the publication");
    }

    bool readerAsked      = false;
    const ExecPlan *readerPlan = nullptr;
    std::atomic<bool> readerEntered{false};
    std::atomic<bool> readerDone{false};
    std::thread reader([&] {
        readerEntered.store(true, std::memory_order_release);
        readerPlan = &execPlanAtVersion(layout, &readerAsked);
        readerDone.store(true, std::memory_order_release);
    });
    if (!waitUntil(readerEntered, kReachWindow)) {
        publicationReleased.store(true, std::memory_order_release);
        writer.join();
        reader.join();
        return missing("the reader thread never ran");
    }
    // The reader is running now and the filling thread is still inside the publication: a reader
    // that does not wait for it answers inside this window.
    const bool readerEarly = waitUntil(readerDone, kReaderWindow);
    publicationReleased.store(true, std::memory_order_release);
    writer.join();
    reader.join();

    os << "PLANPUBLISH reader-early=" << (readerEarly ? 1 : 0)
       << " reader-asked=" << (readerAsked ? 1 : 0) << " writer-asked=" << (writerAsked ? 1 : 0)
       << " same-plan=" << (readerPlan == writerPlan ? 1 : 0) << "\n";
    return passResultFunction(program);
}

CAMEL_PASS_KERNEL(
    planPublishKernel,
    kPlanPublishTestPass,
    camel::execute::makePass<PlanPublishTestPass>());
