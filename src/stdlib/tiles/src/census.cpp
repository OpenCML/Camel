// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The operator surface of a program, grouped by what the device can run (`tiles::census`).

#include "camel/core/operator_table.h"
#include "camel/execute/pass/opt.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/resources.h"
#include "tiles/internal/adam_decomposition.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/placement.h"
#include "tiles/internal/regions.h"

#include <memory>
#include <ostream>
#include <set>
#include <string>
#include <string_view>

namespace camel::tiles {
namespace {
namespace rt = runtime;

/// The census covers the tensor computations and parameter-tree updates declared by these modules.
bool onSurface(std::string_view uri) {
    const std::string_view module = uri.substr(0, uri.find(':'));
    return module == "tensor" || module == "nn";
}

/// The distinct surface operators, grouped by compiler recipe. A device recipe can still require
/// particular operand types, extents or index contracts at a call site.
///
/// Two kinds of surface operator are in neither group, as in the region compiler
/// (`region_outline.cpp`): a macro operator (`grad`, `with_grad`) is a pass's
/// business (`std::macro`), never an operator the device cannot run, and an operator with an
/// external effect is the boundary of a device scope rather than a gap.
struct OperatorSurface {
    std::set<std::string> device;
    std::set<std::string> gap;
    std::set<std::string> staticQueries;
    std::set<std::string> decomposed;

    size_t operators() const {
        return device.size() + gap.size() + staticQueries.size() + decomposed.size();
    }
};

OperatorSurface operatorSurface(const rt::ResourceOwner &graphs) {
    OperatorSurface surface;
    auto &table = core::OperatorTable::instance();
    const GpuScopes scopes(graphs);
    for (const auto *graph : rt::ownerReachableGraphs(graphs, rt::ownerRoot(graphs))) {
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const auto ref   = it.ref();
            const auto *node = *it;
            if (node->kind != rt::GCNodeKind::Oper)
                continue;
            const auto oper        = graph->nodeBodyAs<rt::GCOperBody>(ref)->oper;
            const std::string name(table.uri(oper));
            if (!onSurface(name) || table.isMacro(oper))
                continue;
            const auto adam = classifyAdamOperator(oper);
            if (adam == AdamOperator::HostMetadata)
                continue;
            if (!touchesNothing(oper))
                continue;
            if (adam == AdamOperator::Initialize || adam == AdamOperator::Update) {
                (canDecomposeAdam(*graph, ref, scopes, adam) ? surface.decomposed : surface.gap)
                    .insert(name);
                continue;
            }
            const auto *lowering = operatorLowering(oper);
            if (lowering && lowering->kind == LoweringKind::StaticQuery)
                surface.staticQueries.insert(name);
            else
                (lowering && lowering->supported() ? surface.device : surface.gap).insert(name);
        }
    }
    // The report counts distinct names. For Adam, a supported device call classifies the name
    // even when another call to the same operator stays on the host.
    for (const auto &name : surface.decomposed)
        surface.gap.erase(name);
    return surface;
}

/// One line of counts, then one line per operator, sorted within each recipe group.
std::string censusReport(const rt::ResourceOwner &graphs) {
    const OperatorSurface surface = operatorSurface(graphs);
    std::string report            = "TILES_CENSUS ops=" + std::to_string(surface.operators()) +
                                    " device=" + std::to_string(surface.device.size()) +
                                    " gap=" + std::to_string(surface.gap.size());
    if (!surface.staticQueries.empty())
        report += " static=" + std::to_string(surface.staticQueries.size());
    if (!surface.decomposed.empty())
        report += " decomposed=" + std::to_string(surface.decomposed.size());
    report += '\n';
    for (const std::string &name : surface.device)
        report += "TILES_CENSUS_DEVICE " + name + '\n';
    for (const std::string &name : surface.gap)
        report += "TILES_CENSUS_GAP " + name + '\n';
    for (const std::string &name : surface.staticQueries)
        report += "TILES_CENSUS_STATIC " + name + '\n';
    for (const std::string &name : surface.decomposed)
        report += "TILES_CENSUS_DECOMPOSED " + name + '\n';
    return report;
}

/// Prints the operator surface and hands the program back unchanged: the census is a reading of the
/// program as the pipeline wrote it, and a reading changes nothing, so a pipeline may go on with
/// the program it was given. That is the shape the other passes that only report have
/// (`test::probe_handle`), and it is what a call needs: a pass taken as a value is written
/// `(f: F) => F!` and has a program to hand back, where a pass that returned nothing left the call
/// with nothing to return (the internal error `PassInternalError`).
class CensusPass final : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const rt::Program *program, std::ostream &os) override {
        os << censusReport(rt::frozenResourceOwner(*program));
        return passResultFunction(program);
    }
};
} // namespace

void registerCensusPass() {
    registerModulePass("tiles:census", [](const core::context::context_ptr_t &context) {
        return std::make_unique<CensusPass>(context);
    });
}
} // namespace camel::tiles
