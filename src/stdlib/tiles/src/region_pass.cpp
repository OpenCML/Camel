// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Public region compilation pass. Device selection happens at execution time.

#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/tags.h"
#include "camel/execute/pass/opt.h"
#include "camel/execute/pass/params.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/opt/generic.h"
#include "camel/runtime/canonical.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "tiles/internal/adam_decomposition.h"
#include "tiles/internal/closure_targets.h"
#include "tiles/internal/compiled_scope.h"
#include "tiles/internal/placement.h"
#include "tiles/internal/regions.h"
#include "tiles/internal/residency.h"
#include "tiles/internal/resident_capture.h"
#include "tiles/internal/terminal_lift.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <memory>
#include <ostream>
#include <unordered_map>
#include <utility>

namespace camel::tiles {
namespace {
void writeCallTargets(const runtime::Program &program, core::OperId executor, std::ostream &out) {
    namespace rt = runtime;
    using Kind   = rt::GCNodeKind;
    auto *root   = program.root();
    if (!root)
        return;
    // Use the same frozen graph order and node numbering as the standard JGIR dump.
    const auto graphs = rt::runGraphs(program, root);
    const rt::CanonicalProgram canonical(program, *root);
    const auto owner = rt::frozenResourceOwner(program);
    const ClosureTargets targets(owner, *root);
    std::unordered_map<const rt::GCGraph *, size_t> ordinal;
    std::vector<size_t> submissions;
    submissions.reserve(graphs.size());
    for (size_t i = 0; i < graphs.size(); ++i) {
        const auto *graph = graphs[i];
        ordinal.emplace(graph, i);
        submissions.push_back(std::ranges::count_if(rt::liveNodesOf(*graph), [&](auto node) {
            return graph->node(node)->kind == Kind::Oper &&
                   graph->nodeBodyAs<rt::GCOperBody>(node)->oper == executor;
        }));
    }

    auto calls = nlohmann::json::array();
    for (size_t i = 0; i < graphs.size(); ++i) {
        const auto &graph = *graphs[i];
        const bool local  = canonical.order(graph).empty() && graph.nodeCount() != 0;
        const auto order  = local ? rt::canonicalNodeOrder(program, graph) : canonical.order(graph);
        const auto numbers =
            local ? rt::canonicalNodeNumbers(program, graph) : canonical.numbers(graph);
        const auto caller = std::format("g{}", i);
        for (auto node : order) {
            const auto kind = graph.node(node)->kind;
            if (kind != Kind::Func && kind != Kind::Call)
                continue;
            const auto *callee =
                kind == Kind::Func
                    ? (owner.callee ? dynamic_cast<const rt::GCGraph *>(owner.callee(graph, node))
                                    : nullptr)
                    : targets.at(graph, node);
            const auto found = ordinal.find(callee);
            nlohmann::json row{
                {"caller", caller},
                {"call", std::format("{}n{}", caller, numbers.at(node))},
                {"kind", kind == Kind::Func ? "FUNC" : "CALL"},
                {"callee", nullptr},
                {"status", "unresolved"},
                {"callee_exec_blocks", nullptr}};
            if (found != ordinal.end()) {
                row["callee"]             = std::format("g{}", found->second);
                row["status"]             = "singleton";
                row["callee_exec_blocks"] = submissions[found->second];
            }
            calls.push_back(std::move(row));
        }
    }
    out << "TILES_CALL_TARGETS "
        << nlohmann::json{{"schema", 1}, {"calls", std::move(calls)}}.dump() << '\n';
}

class RegionPass final : public RuntimeGraphRewritePass {
    SegmentDeviceOps preferred_;
    /// Bytes of constants the fold this pass runs may materialize: the `constant_budget` its
    /// declaration gives (`stdlib/tiles.cml`), read from the pass arguments and handed here. The
    /// fold is the one `std::cxx::fold` runs (`foldTypedOperators`), and the number is the
    /// declaration's, so no default is stated here (see config.h, RewriteConfig).
    size_t constantBudgetBytes_;
    bool safeFp_;
    bool reportCalls_;

  public:
    RegionPass(
        const core::context::context_ptr_t &context, SegmentDeviceOps preferred,
        size_t constantBudgetBytes, bool safeFp, bool reportCalls)
        : RuntimeGraphRewritePass(context), preferred_(std::move(preferred)),
          constantBudgetBytes_(constantBudgetBytes), safeFp_(safeFp), reportCalls_(reportCalls) {}
    const Function *apply(const runtime::Program *program, std::ostream &out) override {
        const auto owner = runtime::frozenResourceOwner(*program);
        // A `#on(tiles::gpu(0))` scope's gradient is not expanded here: `grad` and `with_grad` are
        // macro operators, and the pass that builds their derived graph ahead of time is
        // `std::macro` (design principles 9.8), which the pipeline writes before this one. This
        // pass is a consumer of that work, never its author: a scope that still holds an unexpanded
        // macro operator is refused and the message names `std::macro`
        // (docs/design/targets/gpu/compile.cn.md 1).
        //
        // The placement decision this step pins: the report is the query's answer for every
        // graph, printed before any rewrite of this pass. It does not choose an executor; it
        // makes the answer observable, and a later step is where refusal and selection act on
        // it. A derived graph the expansion published is a graph like any other here, and the
        // report shows the placement it inherited from its primal (plan 2.3).
        out << placementReport(owner);
        // The residency conclusion of the same program (plan 3.2): which block each value lives
        // in, which values change class at a boundary, and what a call between two graphs of one
        // class moves (nothing: a parameter follows its argument's block). Printed beside the
        // placement report, before the rewrite, and empty for a program that writes no fact, so
        // an untagged program's output is unchanged. It reads the graph; it inserts no node yet.
        out << residencyReport(owner);
        // What the segmentation decides depends on which operators are still in the graph, and one
        // family of them is not an operator at all: a fact of an argument's type (`shape`, `numel`,
        // `dim`) is a constant the type folder answers, and the device path has no program for it
        // because there is nothing to compute.
        //
        // `std::opt::fold` folds those, and a pipeline that names it before this pass leaves nothing
        // for this step to do. The pass cannot require that pass (its contract is to consume the
        // program it is handed, and a pipeline may reasonably not optimize), so it runs the same
        // fold -- `foldTypedOperators` is the very function `std::opt::fold` reaches, called once
        // here. It runs before the cut and not inside a segment: a segment that folded for itself
        // would fold the same node once per segment, and every repetition is an operator call and
        // an allocation the report of the run would show. The reports above are printed first
        // because they are the reading of the program this pass was handed.
        program            = foldTypedOperators(context_, program, constantBudgetBytes_);
        program            = specializePlacementCalls(*context_, *program);
        program            = decomposeAdam(*context_, program);
        // A loop whose condition is a runtime comparison delivers its state rounds as a stream,
        // and a program that only asks that stream for its last value is asking for the loop's
        // final state: hand the state out directly so the loop's body is one region instead of a
        // reader graph the device has no programs for. The loop's own reads are unchanged.
        program            = liftTerminalLoops(*context_, program);
        size_t count    = 0;
        slot_t refusal  = NullSlot;
        const auto *result = outlineRegions(
            *context_,
            program,
            program->root(),
            preferred_.execute,
            preferred_.executeUri,
            count,
            &preferred_,
            /*refuseGpuScopes=*/true,
            &refusal,
            /*outlinesForDevice=*/false,
            safeFp_,
            &out);
        if (refusal != NullSlot) {
            // A `#on(tiles::gpu(0))` scope holds an operator the device cannot run: the pass cannot
            // keep the scope's promise, so it fails, and its failure is an error value (design
            // principles 10.1). The driver stops the pipeline at this pass and reports it the way
            // an error value nobody handled is (3.9). The diagnostic is the other refusal, the
            // missing `std::macro`: the graphs are left unrewritten in both cases.
            failWithErrorValue(refusal);
            return nullptr;
        }
        // The segments above moved host bodies to the device: a body the device runs touches the
        // ambient `tiles:driver`, and the type over it still spells what the host body did. The
        // type is what a caller reads (analysis 4.1), so it is brought up to the body here -- by
        // this pass, which is the one that changed the body -- and never by widening the check.
        // A commit delivers new graph versions; the region facts a later compile reads are
        // carried from the versions of `result` to the versions the last commit delivered.
        runtime::ProgramHold resultHold(*context_, result);
        runtime::CommittedGraphs tracked = trackGraphs(runtime::frozenResourceOwner(*result));
        runtime::CommittedGraphs moved;
        const auto *compiled = settleDeclarations(*context_, result, &moved);
        advanceTrackedGraphs(tracked, moved);
        runtime::ProgramHold compiledHold(*context_, compiled);
        if (count) {
            compiled = carryRecursiveResidentInputs(
                *context_,
                compiled,
                core::OperatorTable::instance().intern(preferred_.uploadUri),
                &moved);
            advanceTrackedGraphs(tracked, moved);
            compiledHold = runtime::ProgramHold(*context_, compiled);
        }
        if (count) {
            compiled = shareHostCaptureReads(
                *context_,
                compiled,
                core::OperatorTable::instance().intern(preferred_.downloadUri),
                &moved);
            advanceTrackedGraphs(tracked, moved);
            compiledHold = runtime::ProgramHold(*context_, compiled);
        }
        if (compiled)
            carryTargetFacts(
                context_->factsStore(),
                deliveredGraphs(tracked, runtime::frozenResourceOwner(*compiled)));
        if (reportCalls_ && compiled)
            writeCallTargets(
                *compiled,
                core::OperatorTable::instance().intern(preferred_.executeUri),
                out);
        return passResultFunction(compiled);
    }
};
} // namespace
void registerRegionPass(SegmentDeviceOps preferred) {
    // The defaults for the fold budget and numerical policy come from `stdlib/tiles.cml`.
    PassDescriptor descriptor;
    descriptor.make =
        [preferred](const core::context::context_ptr_t &context, const PassArgs &args) {
            return std::make_unique<RegionPass>(
                context,
                preferred,
                camel::execute::constantBudgetOf(args),
                args.getBool("safe_fp"),
                args.getBool("report_calls"));
        };
    registerModulePass("tiles:compile", std::move(descriptor));
    // The pass reads the kernel, tile and permission facts of the nodes it compiles.
}
} // namespace camel::tiles
