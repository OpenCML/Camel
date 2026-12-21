// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The bytecode hand-off of the parallel scheduler: which graphs are serial
// (prepareBytecodeHandoff; the rule is stated at "Bytecode hand-off" in taskflow.h), and the
// per-thread interpreters that run them (TaskflowBytecodeHandoff, handoff.h).

#include "handoff.h"

#include "camel/core/global_config.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/execute/executor.h"
#include "camel/execute/observer.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/build_mode.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"

#include <format>
#include <iostream>
#include <unordered_map>

using camel::runtime::GCGraph;

// ---------------------------------------------------------------------------------------------
// TaskflowBytecodeHandoff
// ---------------------------------------------------------------------------------------------

TaskflowBytecodeHandoff::TaskflowBytecodeHandoff(ctx::context_ptr_t context)
    : context_(std::move(context)) {}

// The interpreters go before the image they run (members are destroyed in reverse order).
TaskflowBytecodeHandoff::~TaskflowBytecodeHandoff() = default;

uint64_t TaskflowBytecodeHandoff::nextRunId() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

void TaskflowBytecodeHandoff::build(
    const camel::runtime::Program &program, std::span<GCGraph *const> graphs,
    bool allowRuntimeGraphs, bool emitWaits) {
    image_.build(context_, program, graphs, allowRuntimeGraphs, emitWaits);
}

TaskflowBytecodeHandoff::Interpreter &TaskflowBytecodeHandoff::interpreterOfThisThread() {
    struct Slot {
        uint64_t runId           = 0; // never a run: ids start at 1
        Interpreter *interpreter = nullptr;
    };
    thread_local Slot slot;
    if (slot.runId == runId_) [[likely]] {
        return *slot.interpreter;
    }
    // The thread's first hosted call of this run. Constructing the interpreter registers its
    // frame pool with the allocator (under the allocator's own lock); the pool is empty until
    // the caller takes a frame from it.
    auto owned = std::make_unique<Interpreter>(context_, image_);
    slot       = {runId_, owned.get()};
    std::lock_guard lock(interpretersMutex_);
    interpreters_.push_back(std::move(owned));
    return *slot.interpreter;
}

void TaskflowBytecodeHandoff::pollSafepoint(void *host, std::string_view reason) {
    // What evalGraph does at a graph boundary, and then back into the region: the interpreter
    // goes on reading frames as soon as this returns.
    auto &region = *static_cast<TaskflowGcRegion *>(host);
    region.safepoint(reason);
    region.enter();
}

TaskflowBytecodeHandoff::Stats TaskflowBytecodeHandoff::stats() {
    Stats total;
    total.graphs    = image_.entries().size();
    total.bytecodes = image_.codes().size();
    total.appended  = image_.appendedGraphs();
    std::lock_guard lock(interpretersMutex_);
    total.interpreters = interpreters_.size();
    for (const auto &interpreter : interpreters_) {
        total.calls += interpreter->calls;
        if constexpr (camel::profile::kProfile) {
            const auto waits = interpreter->vm.waitStats();
            total.suspends += waits.suspends;
            total.resumes += waits.resumes;
            total.dueNow += waits.dueNow;
            total.fallbackNested += waits.fallbackNested;
            total.fallbackProducer += waits.fallbackProducer;
            total.fallbackOther += waits.fallbackOther;
        }
    }
    return total;
}

// ---------------------------------------------------------------------------------------------
// Which graphs are serial
// ---------------------------------------------------------------------------------------------

TaskflowExecSchedPass::TaskflowExecSchedPass(
    const ctx::context_ptr_t &ctx, size_t max_concurrent_tasks)
    : RuntimeGraphSchedulePass(ctx), executor_(workerCount(ctx, max_concurrent_tasks)) {
    if (ctx) {
        // The same count as on the other schedulers, with the same default (design
        // principles 3.9).
        maxRecursionDepth_ = camel::execute::recursionLimit(*ctx).frames;
        framePool_.setActivities(&ctx->frameActivities());
    }
}

TaskflowExecSchedPass::~TaskflowExecSchedPass() {
    // The hand-off goes before the pool does (it is declared after it), and a thread that is still
    // running a hosted call reads the interpreter the hand-off owns: whatever the last run left on
    // the pool has to be finished first.
    executor_.wait_for_all();
}

std::string_view TaskflowExecSchedPass::serialObstacle(const GraphPlan &plan) const {
    return obstacleOf(plan, true);
}

std::string_view TaskflowExecSchedPass::compilableObstacle(const GraphPlan &plan) const {
    return obstacleOf(plan, false);
}

std::string_view
TaskflowExecSchedPass::obstacleOf(const GraphPlan &plan, bool requireOperatorBodies) const {
    auto *graph = plan.graph;
    // The frame layout is the plan's own subject (section 13) and not on the face.
    if (!graph->hasFrameLayout()) {
        return "it has no frame layout";
    }
    // A graph whose exit turns a fault into the error of the value it hands on is one activation
    // of a fault domain, and the domain is opened by the walk that runs the call to it
    // (`TaskflowExecSchedPass::callGraph`, design principles 3.9). An interpreter is a run of its
    // own and has no domain to give: handed one of these, it would answer the caller with the raw
    // value and let the fault travel as a diagnostic. So such a graph is never handed off, and the
    // walk that knows where the boundary stands is the one that runs it.
    if (opensFaultBoundary(graph)) {
        return "its own exit is a fault boundary";
    }
    // A repetition over a stream is run by the walk that meets it, one pull per round, and a
    // repetition that delivers its sequence as a stream is where that stream's rounds run: neither
    // has a meaning inside an interpreter, which would open the consumption with its own opener and
    // has no places for the producer's graph. Only the graphs holding one of the two are left to
    // the walk; every other graph of the run is handed off as before.
    for (const camel::runtime::ExecLoop &loop : plan.shared->loops) {
        if (loop.cursorSlot != UINT32_MAX) {
            return "a repetition of it reads a stream, one pull per round";
        }
        if (loop.delivers) {
            return "a repetition of it delivers its sequence as a stream";
        }
    }
    // Everything else here is the graph's content, so it is asked of the face: the nodes it has,
    // what each one is, and the operator it names. `nodes()` skips exactly the places that carry no
    // answer -- a merge and a tombstone take no place in the view -- and both answered
    // `default:` here, so the set of nodes this loop speaks about is the same.
    const camel::graph::GraphView &view = graph->view();
    for (const camel::graph::NodeRef ref : view.nodes()) {
        switch (view.kindOf(ref)) {
        case camel::graph::NodeKind::Call:
            // The callee is a value here, so whether its exit is a fault boundary cannot be judged
            // before the run. A call whose callee turned out to be one would lose its domain in
            // the interpreter (see the direct call below), so it is refused on the safe side.
            return "it calls a function value";
        case camel::graph::NodeKind::Func: {
            // A callee by id: the program's table is keyed by `GraphId`, which the face does not
            // answer (CalleeRef names the value, not the id).
            const auto *callee = programs_.of(graph).calleeOf(*graph, ref);
            if (callee == nullptr) {
                return "a direct call has no callee graph";
            }
            // A call of a graph whose exit turns a fault into the error of the value it hands on
            // (a `try` block's body) is one activation of a fault domain, and the boundary is
            // opened by the walk that runs the call. An interpreter has no domain of its own, so
            // handing such a graph off would lose the boundary: the graph keeps the walk.
            if (opensFaultBoundary(callee)) {
                return "it calls a graph whose exit is a fault boundary";
            }
            break;
        }
        case camel::graph::NodeKind::Oper: {
            // A CAST, a COPY, a FILL and an ACCS carry the kind `Oper` and name no operator record
            // (graph_view.h); the record is what "an operator has no body" was asked of. The
            // bytecode compiler compiles those four nodes itself (FastVMHostImage::build compiles
            // with std::fvm's own strategy), so a graph that only has them to show is still one
            // sequential run's worth of bytecode: `requireOperatorBodies` is the strict rule for
            // the serial set, and it is not asked of the graphs a loop adds (see
            // prepareBytecodeHandoff).
            if (!view.isOperRecord(ref)) {
                if (requireOperatorBodies) {
                    return "an operator has no body";
                }
                break;
            }
            const auto &table              = camel::core::OperatorTable::instance();
            const camel::core::OperId oper = view.operatorOf(ref);
            // The higher-order operators declare that they call function values
            // (OperatorTraits::callsGraphs).
            const auto traits = table.find(oper);
            if (traits && traits->callsGraphs) {
                return "it has a higher-order operator";
            }
            if (!context_->execMgr().findWithoutImport(std::string(table.uri(oper)))) {
                return "an operator of it is not loaded yet";
            }
            break;
        }
        default:
            break;
        }
    }
    // A plan that is not structured is evaluated node by node in the linear order: nothing of
    // it runs as a task graph.
    if (plan.structured) {
        for (const auto &scope : plan.scopes) {
            if (!scope->sequential) {
                return "a scope of it runs as a task graph";
            }
        }
    }
    // A repetition whose rounds may run in blocks is not one sequential run either. A plan that
    // holds one is never structured -- the scopes are what a loop refuses ("it has a loop") -- so
    // the test above says nothing about it, and a graph whose only parallel work is an EACH was
    // serial here: handed to the bytecode interpreter whole, its repetition never reached the walk
    // that runs the rounds in blocks (runEachInBlocks). The repetition is what the scheduler holds
    // the graph for, so it is an obstacle to "one sequential run" in both modes: the serial set and
    // the image a loop adds.
    for (const uint8_t inBlocks : plan.eachInBlocks) {
        if (inBlocks != 0) {
            return "it has a repetition whose rounds can run at once";
        }
    }
    return {};
}

void TaskflowExecSchedPass::prepareBytecodeHandoff(GCGraph *root) {
    // The interpreters of the previous hand-off go before the image they read, and nothing of them
    // may still be on the pool: a hosted call of that run would reach an image that is gone. This
    // is the one place the pool is certainly quiet again, so the old hand-off is dropped here.
    executor_.wait_for_all();
    handoff_.reset();
    const bool diag = options_.diag;
    const auto off  = [&](std::string_view why) {
        if (diag) {
            std::cerr << std::format("[taskflow] bytecode hand-off is off: {}\n", why);
        }
    };
    if (!options_.bytecode) {
        return off("std::prl bytecode=false");
    }
    if (forceLinear_) {
        return off("std::prl linear=true asks for the node-by-node evaluator");
    }
    // The interpreter reports to an execution observer from whichever thread runs it, and in
    // inspection mode it keeps one "current origin" for the whole process: both are for one
    // thread. (A debugger runs a program on std::fvm instead of this scheduler anyway.)
    if (camel::execute::executionObserver() != nullptr ||
        InternalGlobalConfig::IsInspectionMode()) {
        return off("an execution observer or the inspection mode is active");
    }
    // The counted-block check names the plan node under which a box was made. The scheduler's
    // evaluator brackets each operator with its node; a graph run as bytecode has no such
    // brackets, and the hand-off image does not register the pc ranges through which the anchor
    // maps an instruction back to its node, so a box made there would be reported without a node.
    // With the check on, the scheduler runs its own walk and the reading names the plan's nodes.
    if (camel::core::mm::allocatorChecks().printForeignResources) {
        return off("the counted-block check reads the scheduler's own operator anchors");
    }

    // P = 1 has one execution path: every graph the run can reach is compiled into the image and
    // the entry graph runs on the calling thread's interpreter. There is no classification and no
    // fallback to the walk: a compile failure is the run's failure, and a graph the run creates
    // later is appended to the same image by its interpreter. The explicit opt-outs above still
    // hold. P > 1 keeps the classification below until the scheduler runs all its graphs that way.
    if (executor_.num_workers() == 1) {
        const std::vector<GCGraph *> reachable =
            camel::runtime::collectReachableGraphs(programs_.of(root), root);
        for (GCGraph *graph : reachable) {
            (void)planFor(graph);
        }
        auto handoff = std::make_unique<TaskflowBytecodeHandoff>(context_);
        handoff
            ->build(programs_.of(root), reachable, /*allowRuntimeGraphs=*/true, /*emitWaits=*/true);
        // The image owns all entries; the scheduler's plan names the entry of every graph it
        // knows, and a graph created later is resolved and appended by the interpreter
        // (fastvm.cpp, graphEntryPc).
        for (const auto &[graph, pc] : handoff->entries()) {
            planFor(graph)->bytecodeEntry = pc;
        }
        handoff_ = std::move(handoff);
        return;
    }

    // Every graph the run can reach without creating one, in a fixed order (the order of the
    // image). Their plans are built here; the run would build them at their first call.
    const std::vector<GCGraph *> graphs =
        camel::runtime::collectReachableGraphs(programs_.of(root), root);
    std::unordered_map<GCGraph *, size_t> indexOf;
    indexOf.reserve(graphs.size());
    for (size_t i = 0; i < graphs.size(); ++i) {
        indexOf.emplace(graphs[i], i);
    }

    // Conditions 1 to 4 for each graph by itself, and who calls whom directly.
    std::vector<std::string_view> obstacle(graphs.size());
    // The same conditions for a graph the scheduler would run as one sequential call: a body-less
    // operator is not an obstacle there (see "A loop with nothing to split" below).
    std::vector<std::string_view> loopObstacle(graphs.size());
    std::vector<std::vector<size_t>> callersOf(graphs.size());
    std::vector<std::vector<size_t>> calleesOf(graphs.size());
    std::vector<size_t> spoiled; // not serial, callers not yet told
    for (size_t i = 0; i < graphs.size(); ++i) {
        auto *graph                         = graphs[i];
        const camel::graph::GraphView &view = graph->view();
        obstacle[i]                         = serialObstacle(*planFor(graph));
        loopObstacle[i]                     = compilableObstacle(*planFor(graph));
        // The same set of nodes as before: a merge, a tombstone and a placeholder answer no kind
        // here, and none of them is the FUNC node this asks about.
        for (const camel::graph::NodeRef ref : view.nodes()) {
            if (view.kindOf(ref) != camel::graph::NodeKind::Func) {
                continue;
            }
            const auto callee = indexOf.find(programs_.of(graph).calleeOf(*graph, ref));
            if (callee != indexOf.end()) {
                callersOf[callee->second].push_back(i);
                calleesOf[i].push_back(callee->second);
            } else {
                if (obstacle[i].empty()) {
                    obstacle[i] = "it calls a graph outside the program's graphs";
                }
                if (loopObstacle[i].empty()) {
                    loopObstacle[i] = "it calls a graph outside the program's graphs";
                }
            }
        }
        if (!obstacle[i].empty()) {
            spoiled.push_back(i);
        }
    }
    // Closure under direct calls: a graph that calls a graph that is not serial is not serial.
    // What is left is the largest set that satisfies the definition; a recursion whose bodies
    // all pass stays in it.
    while (!spoiled.empty()) {
        const size_t callee = spoiled.back();
        spoiled.pop_back();
        for (size_t caller : callersOf[callee]) {
            if (obstacle[caller].empty()) {
                obstacle[caller] = "it calls a graph that is not serial";
                spoiled.push_back(caller);
            }
        }
    }

    // ---- A loop with nothing to split ---------------------------------------------------------
    //
    // A body with a LOOP in it cannot be cut into scopes (buildStructuredPlan refuses it with "it
    // has a loop"), so the scheduler can only walk it node by node -- and a walk costs four to six
    // times the bytecode of the same graph (design principles 9.10). A graph that has a loop and
    // nothing the scheduler could split is therefore run as bytecode too: the compiler is what
    // judges whether it can be one sequential run, and every condition of "serial" still refuses
    // it, except that a CAST, a COPY, a FILL and an ACCS -- the nodes of the kind `Oper` that name
    // no operator record -- are compiled by the compiler itself, so they are not an obstacle
    // (compilableObstacle above; build() below refuses the image if the compiler cannot take one).
    //
    // The image is compiled and linked as a whole, so a graph a compiled graph calls must be in it:
    // the set is closed under direct calls, and one whose callee cannot be compiled keeps its
    // caller -- and therefore the loop that reaches it -- on the scheduler.
    std::vector<char> loopGraph(graphs.size(), 0);
    for (size_t i = 0; i < graphs.size(); ++i) {
        // The plan's own answer, worked out when the plan was built (exec_plan.h, `bodyHasLoop`).
        // It states a fact of the graph and adds nothing to the rule below.
        loopGraph[i] = planFor(graphs[i])->shared->bodyHasLoop ? 1 : 0;
    }
    std::vector<std::string_view> loopRefusal = loopObstacle;
    std::vector<size_t> loopSpoiled;
    for (size_t i = 0; i < graphs.size(); ++i) {
        if (!loopRefusal[i].empty()) {
            loopSpoiled.push_back(i);
        }
    }
    while (!loopSpoiled.empty()) {
        const size_t callee = loopSpoiled.back();
        loopSpoiled.pop_back();
        for (size_t caller : callersOf[callee]) {
            if (loopRefusal[caller].empty()) {
                loopRefusal[caller] = "it calls a graph that cannot be compiled";
                loopSpoiled.push_back(caller);
            }
        }
    }
    // The image keeps the serial graphs exactly as they were, and adds each loop graph that is one
    // sequential run, with the graphs it calls directly.
    std::vector<char> inImage(graphs.size(), 0);
    for (size_t i = 0; i < graphs.size(); ++i) {
        inImage[i] = obstacle[i].empty() ? 1 : 0;
    }
    std::vector<size_t> pending;
    for (size_t i = 0; i < graphs.size(); ++i) {
        if (!inImage[i] && loopGraph[i] != 0 && loopRefusal[i].empty()) {
            inImage[i] = 1;
            pending.push_back(i);
        }
    }
    while (!pending.empty()) {
        const size_t caller = pending.back();
        pending.pop_back();
        for (size_t callee : calleesOf[caller]) {
            if (!inImage[callee]) {
                inImage[callee] = 1;
                pending.push_back(callee);
            }
        }
    }

    std::vector<GCGraph *> image;
    for (size_t i = 0; i < graphs.size(); ++i) {
        if (inImage[i]) {
            image.push_back(graphs[i]);
        }
    }
    if (diag) {
        for (size_t i = 0; i < graphs.size(); ++i) {
            if (obstacle[i].empty()) {
                std::cerr << std::format(
                    "[taskflow] graph '{}' is serial: runs as bytecode\n",
                    graphs[i]->view().name());
            } else if (inImage[i] != 0) {
                std::cerr << std::format(
                    "[taskflow] graph '{}' is one sequential run: runs as bytecode (it {})\n",
                    graphs[i]->view().name(),
                    loopGraph[i] != 0 ? "has a loop and nothing to split"
                                      : "is called by a graph with a loop and nothing to split");
            } else {
                std::cerr << std::format(
                    "[taskflow] graph '{}' stays on the scheduler: {}\n",
                    graphs[i]->view().name(),
                    obstacle[i]);
            }
        }
    }
    if (image.empty()) {
        return;
    }

    auto handoff = std::make_unique<TaskflowBytecodeHandoff>(context_);
    try {
        handoff->build(programs_.of(root), image);
    } catch (const std::exception &error) {
        // The hand-off is an optimisation and the evaluator runs every graph: a graph the
        // bytecode compiler refuses (std::fvm would refuse the program) is no reason to fail a
        // run that may never reach it.
        return off(std::format("the bytecode compiler failed: {}", error.what()));
    }
    for (const auto &[graph, pc] : handoff->entries()) {
        planFor(graph)->bytecodeEntry = pc;
    }
    handoff_ = std::move(handoff);
}

