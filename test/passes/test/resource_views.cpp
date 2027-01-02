// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: asks the runtime's one resource walk the same question about every body of one
 * program through the frozen and the draft view, and prints both answers (see resource_views.h).
 */

#include "resource_views.h"
#include "camel/core/resource_semantics.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/frozen_resource_owner.h"

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace camel::core::sem;
namespace sem = camel::core::sem;
namespace rt  = camel::runtime;

/// The parts of one answer, sorted and joined: one part per access (in `sem::toString`'s text, the
/// form the runtime's footprint is written in), one per class it could not name, and `external`.
/// Sorted, because the two walks visit nodes in different orders and the claim is about the set.
std::string answerText(std::vector<std::string> parts) {
    std::sort(parts.begin(), parts.end());
    std::string out;
    for (const std::string &part : parts) {
        out += (out.empty() ? "" : "; ") + part;
    }
    return out.empty() ? "none" : out;
}

std::string anyPart(const AnyUse &use) {
    return std::format("{} {} (any)", accessModeName(use.mode), resourceClassName(use.cls));
}

/// One access, written the way the runtime writes its own: the resource it names, the binding it
/// arrives on, and the mode.
std::string accessPart(
    ResourceClass cls, const std::string &name, ResourceBinding binding, AccessMode mode) {
    return sem::toString(ResourceAccess{
        .resource = {.cls = cls, .name = name},
        .binding  = binding,
        .region   = {},
        .mode     = mode,
    });
}

/// The runtime's footprint of a graph, in the runtime's own language. A capture's mode is dropped:
/// a capture states a position and no mode.
std::string runtimeAnswer(const rt::GraphFootprint &footprint) {
    std::vector<std::string> parts;
    for (const ResourceAccess &access : footprint.accesses) {
        if (access.binding.kind == ResourceBinding::Kind::Capture) {
            parts.push_back(accessPart(
                access.resource.cls, access.resource.name, access.binding,
                AccessMode::ReadModifyWrite));
            continue;
        }
        parts.push_back(sem::toString(access));
    }
    for (const AnyUse &use : footprint.anyOf()) {
        parts.push_back(anyPart(use));
    }
    if (footprint.external()) {
        parts.push_back("external");
    }
    return answerText(std::move(parts));
}

} // namespace

const Function *ResourceViewsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    std::vector<rt::GCGraph *> graphs = rt::collectReachableGraphs(*program, program->root());
    std::sort(graphs.begin(), graphs.end(), [](const rt::GCGraph *a, const rt::GCGraph *b) {
        return a->name() < b->name();
    });
    const rt::ResourceOwner frozenOwner = rt::frozenResourceOwner(*program);
    for (const auto *graph : graphs) {
        const rt::GraphFootprint frozen = rt::footprintOf(frozenOwner, *graph);
        // The public decode: the transaction owns the draft the frozen version is decoded into,
        // and the reading is taken of the draft as it stands.
        const auto transaction                     = rt::GraphTransaction::decode(*program, graph);
        const rt::GraphFootprint draftView         = rt::footprintOf(frozenOwner, transaction->graph());
        const std::string frozenText               = runtimeAnswer(frozen);
        const std::string draftText                = runtimeAnswer(draftView);
        const bool same = frozenText == draftText && frozen.result == draftView.result &&
                          frozen.allocates == draftView.allocates &&
                          frozen.external() == draftView.external() &&
                          frozen.declared == draftView.declared;
        os << "VIEW " << graph->name() << " frozen=" << frozenText << " draft=" << draftText
           << " same=" << (same ? "yes" : "no") << "\n";
    }
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(resourceViewsKernel, kResourceViewsTestPass, camel::execute::makePass<ResourceViewsTestPass>());

