// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * std::profile (see profile.h).
 */

#include "profile.h"

#include "camel/core/context/context.h"
#include "camel/core/effect_trace.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/storage.h"
#include "camel/execute/pass/detail/pass_declarations.h"
#include "camel/execute/pass/detail/pass_spec.h"
#include "camel/execute/pass/params.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

#include <format>
#include <set>
#include <string>
#include <vector>

using camel::runtime::GCGraph;
using camel::runtime::GCNodeKind;
using camel::runtime::LoopView;
using camel::runtime::Program;

namespace {

/// The pass the declaration file writes as one name and a dispatch spec carries as one word, and
/// the two halves the declaration reader takes: `findPassDeclaration` names a pass by its module
/// and its name, so the one spelling lives here and is split, not written twice.
constexpr const char *kPassModule = "std";
constexpr const char *kPassName   = "profile";

/// The parameter that asks for the operator statistics: read where the pass decides whether to
/// profile at all, and again where it hands the flags to the loop.
constexpr const char *kOpStatsParam = "opstats";

std::string profilePassName() { return std::string(kPassModule) + "::" + kPassName; }

/// The nodes of one region of `graph`, the regions nested in it included. Mirrors
/// LoopView::regionNodes for a single region.
std::vector<camel::runtime::gc_node_ref_t>
nodesOfRegion(const GCGraph &graph, uint32_t region) {
    std::vector<camel::runtime::gc_node_ref_t> nodes;
    if (region == 0) {
        return nodes;
    }
    const auto inside = [&](uint32_t candidate) {
        for (int guard = 0; candidate != 0 && guard < 4096; ++guard) {
            if (candidate == region) {
                return true;
            }
            const camel::runtime::GCRegion *held = graph.region(candidate);
            candidate                            = held != nullptr ? held->parent : 0;
        }
        return false;
    };
    for (camel::runtime::gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        if (graph.containsNodeRef(ref) && graph.node(ref) != nullptr &&
            inside(graph.nodeRegion(ref))) {
            nodes.push_back(ref);
        }
    }
    return nodes;
}

/// The operator URIs of a set of nodes, once each, in node order.
std::vector<std::string> operatorUris(
    const GCGraph &graph, const std::vector<camel::runtime::gc_node_ref_t> &nodes) {
    std::vector<std::string> uris;
    std::set<std::string> seen;
    for (const camel::runtime::gc_node_ref_t ref : nodes) {
        const camel::runtime::GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind != GCNodeKind::Oper) {
            continue;
        }
        const auto *body = graph.nodeBodyAs<camel::runtime::GCOperBody>(ref);
        if (body == nullptr) {
            continue;
        }
        std::string uri(body->uri());
        if (seen.insert(uri).second) {
            uris.push_back(std::move(uri));
        }
    }
    return uris;
}

std::string joined(const std::vector<std::string> &texts, size_t limit = 6) {
    std::string out;
    for (size_t i = 0; i < texts.size(); ++i) {
        if (i == limit) {
            out += std::format(", ... {} more", texts.size() - limit);
            break;
        }
        out += (i == 0 ? "" : ", ") + texts[i];
    }
    return out;
}

} // namespace

bool profileAsksKernelTiming(
    const std::vector<std::string> &passes, const camel::core::context::context_ptr_t &ctx) {
    for (const auto &spec : passes) {
        camel::execute::detail::ParsedSpec parsed;
        if (camel::execute::detail::parsePassSpec(spec, parsed)) {
            continue; // the dispatch reports a specification that does not parse
        }
        if (parsed.name != profilePassName()) {
            continue;
        }
        // The declaration is what says which parameters this pass has: the pass is declared in the
        // standard library's declaration file, so the reader of its parameters belongs with it.
        const auto *declaration =
            camel::execute::detail::findPassDeclaration(kPassModule, kPassName, ctx);
        if (declaration == nullptr) {
            continue;
        }
        PassArgs args;
        if (camel::execute::detail::bindArgs(parsed.name, declaration->params, parsed, args)) {
            continue; // the dispatch reports the parameter that does not bind
        }
        if (args.getBool(kOpStatsParam)) {
            return true;
        }
    }
    return false;
}

ProfilePass::ProfilePass(
    const camel::core::context::context_ptr_t &ctx, camel::profile::ReportOptions options,
    std::string jsonPath, int gcStats, bool typeStats, std::string effectTracePath, bool opStats,
    bool variantTrace, bool blockTrace, bool commitCheckCounts, bool liveVersionHolders)
    : RuntimeGraphRewritePass(ctx), options_(options), jsonPath_(std::move(jsonPath)),
      gcStats_(gcStats), typeStats_(typeStats), effectTracePath_(std::move(effectTracePath)),
      opStats_(opStats), variantTrace_(variantTrace), blockTrace_(blockTrace),
      commitCheckCounts_(commitCheckCounts), liveVersionHolders_(liveVersionHolders) {
    // What a construction that does not come through the command line keeps: the flag is set here,
    // where this pass is built. The command line's own word is read earlier, before the program
    // compiles (`pipelineAsksKernelTiming`, called from
    // src/tools/camel-cli/main.cpp): a module's kernel map is built while the program compiles, and
    // only a flag that is already set reaches it -- this constructor runs when the pipeline builds
    // the passes, which is after the map it decides has been built. It records nothing in the
    // session: a run that wants only this table does not pay for the profiler.
    if (opStats_) {
        camel::profile::setKernelTiming(true);
    }
    // The commit-check counts are asked and answered later than the kernel map: a commit runs
    // inside the program, so this constructor is early enough, and it is the one place a
    // construction that does not come through the command line reaches. Nothing is printed unless
    // the site that prints finds the word and a profile build (camel/profile/build_mode.h).
    if (commitCheckCounts_) {
        camel::profile::setCommitCheckCounts(true);
    }
    // The live-version holders, the same way: the sweep that prints the line runs inside the
    // program, so this constructor is early enough. Off is the default, and a profile run that
    // never names the parameter writes nothing (camel/profile/build_mode.h, kProfile).
    if (liveVersionHolders_) {
        camel::profile::setLiveVersionHolders(true);
    }
}

const Function *ProfilePass::apply(const Program *program, std::ostream &os) {
    (void)os;
    // A pass that only turns on a diagnostic (gc_stats, type_stats, effect_trace, with report=false
    // and hints=false) must not start the profiler: its instrumentation would slow the run down
    // and change what a benchmark measures.
    if (options_.report || !jsonPath_.empty()) {
        camel::profile::enable();
        camel::profile::setReportOptions(options_);
        camel::profile::setJsonPath(jsonPath_);
    }
    // The diagnostics the pass can also turn on. They are set before any pass can execute the
    // program.
    if (gcStats_ > 0) {
        camel::core::mm::enableStatsReport(gcStats_);
    }
    if (typeStats_) {
        camel::core::type::enableTypeStatsReport();
    }
    if (!effectTracePath_.empty()) {
        camel::core::effect_trace::setTraceFile(effectTracePath_);
    }
    if (blockTrace_) {
        // Where the block space's bytes go, counted per size class: the reading is of the
        // allocator, and its line is printed with the rest of the exit report (mm.h,
        // enableBlockTrace).
        camel::core::mm::enableBlockTrace(true);
    }
    if (variantTrace_) {
        // A reading of the runtime, not of the session: one line per value whose type is read while
        // it is relocated, and nothing is recorded for the report.
        camel::profile::setVariantTrace(true);
    }
    if (options_.hints) {
        camel::profile::enable();
        camel::profile::setReportOptions(options_);
        noteLoopsOf(*program);
    }
    return passResultFunction(program);
}

void ProfilePass::noteLoopsOf(const Program &program) {
    if (program.root() == nullptr) {
        return;
    }
    const camel::source::source_context_ptr_t sources = context_->sourceContext();
    for (auto *graph : camel::runtime::collectReachableGraphs(program, program.root())) {
        if (graph == nullptr) {
            continue;
        }
        const std::string graphName = graph->name();
        for (camel::runtime::gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            if (!graph->containsNodeRef(ref) || graph->node(ref) == nullptr ||
                graph->node(ref)->kind != GCNodeKind::Loop) {
                continue;
            }
            LoopView view(*graph, ref);
            const std::vector<camel::runtime::gc_node_ref_t> body =
                nodesOfRegion(*graph, view.bodyRegion());
            const std::vector<std::string> uris = operatorUris(*graph, body);

            // Is the body one element-wise chain: every operator of it pure and element-wise, no branch,
// no call of a function, no effect.
            bool elementwise = !uris.empty();
            std::string blocker;
            for (const camel::runtime::gc_node_ref_t node : body) {
                const camel::runtime::GCNode *record = graph->node(node);
                if (record == nullptr) {
                    continue;
                }
                if (record->kind == GCNodeKind::Pick) {
                    elementwise = false;
                    if (blocker.empty()) {
                        blocker = "the body branches";
                    }
                } else if (record->kind == GCNodeKind::Call || record->kind == GCNodeKind::Func) {
                    elementwise = false;
                    if (blocker.empty()) {
                        blocker = "the body calls a function";
                    }
                }
            }
            for (const std::string &uri : uris) {
                const auto traits = camel::core::OperatorTable::instance().find(uri);
                if (!traits.has_value()) {
                    elementwise = false;
                    if (blocker.empty()) {
                        blocker = std::format("`{}` declares no traits", uri);
                    }
                    continue;
                }
                if (!traits->pure || !traits->elementwise) {
                    elementwise = false;
                    if (blocker.empty()) {
                        blocker = std::format("`{}` is not element-wise", uri);
                    }
                }
            }

            // Is the sequence a tensor's elements? The `for` takes an array's elements along its
            // first dimension itself (design principles 7.4: a numeric array does not go through
            // the tensor module's `__iter__`), so no operator in between names it and the type of
            // the sequence answers: a numeric array is the tensor kind.
            bool tensor = false;
            if (const auto iterable = view.iterable(); iterable.has_value()) {
                const camel::runtime::GCNode *sequence = graph->node(*iterable);
                if (sequence != nullptr && sequence->dataType() != nullptr) {
                    tensor = camel::core::type::isNumericArrayType(sequence->dataType());
                }
                if (!tensor) {
                    if (const auto element = view.bodyElementParam(); element.has_value()) {
                        if (const camel::runtime::GCNode *port = graph->node(*element);
                            port != nullptr && port->dataType() != nullptr) {
                            tensor = camel::core::type::isNumericArrayType(port->dataType());
                        }
                    }
                }
            }

            camel::profile::HostLoopHint hint;
            hint.origin      = graph->nodeOrigin(ref);
            hint.graph       = graphName;
            hint.operators   = joined(uris);
            hint.elementwise = elementwise;
            hint.tensor      = tensor;
            // The place in the source, as the diagnostics of the compiler name it.
            if (sources != nullptr && hint.origin != 0) {
                const camel::core::error::CharRange range = sources->resolveOrigin(hint.origin);
                const std::string path               = sources->pathForOrigin(hint.origin);
                if (!path.empty()) {
                    hint.position = std::format(
                        "{}:{}:{}", path, range.start.line, range.start.character);
                    camel::profile::noteLoopPosition(hint.origin, hint.position);
                }
            }
            if (elementwise) {
                hint.reason = std::format(
                    "no device region covers this loop: only a region a module extracts (tiles) "
                    "runs on a device, and nothing places this one there. Its body is a pure "
                    "element-wise chain of {} operator(s), the shape one kernel can run for a "
                    "whole round (device placement is G1/G2 of "
                    "docs/design/targets/gpu/README.cn.md).",
                    uris.size());
            } else {
                hint.reason = std::format(
                    "no device region covers this loop, and its body could not be one kernel "
                    "even then: {}. It runs in the host interpreter.",
                    blocker.empty() ? "the body is not a single element-wise chain" : blocker);
            }
            camel::profile::addHostLoopHint(std::move(hint));
        }
    }
}

using camel::execute::pathArgument;

CAMEL_PASS_KERNEL(
    profileKernel, "std:profile",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        camel::profile::ReportOptions options;
        const int64_t top     = args.getInt("top");
        options.top           = top < 0 ? 0 : static_cast<size_t>(top);
        options.hints         = args.getBool("hints");
        options.report        = args.getBool("report");
        const int64_t gcStats = args.getInt("gc_stats");
        return std::make_unique<ProfilePass>(
            ctx,
            options,
            pathArgument(args, "json"),
            gcStats < 0 ? 0 : static_cast<int>(gcStats),
            args.getBool("type_stats"),
            pathArgument(args, "effect_trace"),
            args.getBool(kOpStatsParam),
            args.getBool("variant_trace"),
            args.getBool("block_trace"),
            args.getBool("commit_check_counts"),
            args.getBool("live_version_holders"));
    });
