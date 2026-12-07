// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A plan, asked from the fact store -- read where the store lives, not where the kind is
 * registered.
 *
 * `std.execPlan` is the fact of the module that reads a plan, so the module registers the kind and
 * computes it (src/stdlib/std/exec/exec_plan.cpp, `buildExecPlan`); the store that keeps the answer
 * and the graph that asks for it are the kernel's. What crosses between them is one value: the id
 * the module installed (camel/runtime/exec_plan_store.h). Everything else a reader needs -- the
 * kind's lookup, the graph's fact store, the version's record of a borrowed plan -- was already
 * here, which is why these definitions are here and not in the module.
 *
 * A graph asking for its plan therefore names no module: `GCGraph::execPlan` (graph.cpp) and the
 * call sites in camel/execute ask `execPlanOf` and `execPlanAtVersion`, the kernel answers, and the
 * module is named only in the error a tree without it gets.
 */

#include "camel/runtime/exec_plan_store.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/frame_layout.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

namespace camel::runtime {
namespace {

/// Where `std::exec` leaves the id of the kind. A function-local static, so the first installation
/// and the first read may come in either order: the slot has no initialization of its own to lose a
/// race with the module's static initializers.
std::atomic<facts::KindId> &installedExecPlanKind() {
    static std::atomic<facts::KindId> kind{facts::kNoKind};
    return kind;
}

} // namespace

void setExecPlanKind(facts::KindId kind) {
    installedExecPlanKind().store(kind, std::memory_order_release);
}

facts::KindId execPlanKind() {
    // One load on the path a back end takes on every call: the installation is a store made while
    // the program loads, so nothing here looks the key up or caches a lookup.
    return installedExecPlanKind().load(std::memory_order_acquire);
}

std::shared_ptr<const ExecPlan> execPlanOf(const GCGraph &graph) {
    const facts::KindId kind = execPlanKind();
    if (kind == facts::kNoKind) {
        throw std::logic_error(
            "no such fact kind 'std.execPlan': the module that registers the execution plan "
            "(std::exec) is not loaded, so there is no plan to read and none is computed here");
    }
    facts::Store *store = facts::storeHolding(graph);
    if (store == nullptr) [[unlikely]] {
        throw std::logic_error(
            "no fact store holds graph '" + graph.name() +
            "': nothing recorded its execution plan, and none is computed here");
    }
    const facts::Anchor anchor{&graph, facts::kWholeGraph};
    std::shared_ptr<const void> plan =
        store->obtainValue(kind, std::span<const facts::Anchor>(&anchor, 1));
    if (!plan) [[unlikely]] {
        throw std::logic_error("Graph '" + graph.name() + "' has no execution plan.");
    }
    return std::static_pointer_cast<const ExecPlan>(plan);
}

const ExecPlan &execPlanAtVersion(const FrameLayout &layout, bool *asked) {
    if (asked != nullptr) {
        *asked = false;
    }
    // Two loads on the steady path: the record's borrow, already filled. The record belongs to one
    // graph version (frame_layout.h), so nothing here has to compare graph identities or keep a
    // thread-local slot: a frame of the version that holds a record borrows exactly that version's
    // plan, and a call that runs another version reaches that version's own record.
    const void *borrowed = layout.execPlan.load(std::memory_order_acquire);
    if (borrowed == nullptr) [[unlikely]] {
        static std::mutex filling;
        std::lock_guard<std::mutex> guard(filling);
        borrowed = layout.execPlan.load(std::memory_order_acquire);
        if (borrowed == nullptr) {
            GCGraph *graph = layout.graph;
            if (graph == nullptr) [[unlikely]] {
                throw std::logic_error(
                    "a frame asked for its version's plan before the version named its graph");
            }
            std::shared_ptr<const ExecPlan> owner = execPlanOf(*graph);
            // The share is taken under this lock and nobody reads it outside it: a call site asks
            // this record whether its plan is there by reading `execPlan` below, which is published
            // after this line with a release store and is only ever read. That is why the share
            // needs no atomic of its own -- a `shared_ptr` copied here while another thread read it
            // would be a race, and `std::prl` runs these calls on several threads.
            layout.execPlanOwner = owner;
            borrowed             = owner.get();
            layout.execPlan.store(borrowed, std::memory_order_release);
            if (asked != nullptr) {
                *asked = true;
            }
        }
    }
    // The cast the record's `const void` borrow is for: `execPlanAtVersion` is the only code that
    // fills the field, it fills it with an `ExecPlan`, and it is the reason frame_layout.h can name
    // the plan only as `const void` (that header cannot include this one).
    return *static_cast<const ExecPlan *>(borrowed);
}

} // namespace camel::runtime