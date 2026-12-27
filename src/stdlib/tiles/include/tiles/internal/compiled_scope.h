// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Internal static-region artifact and fresh-input binding boundary.

#pragma once
#include "camel/runtime/committed_graphs.h"
#include "tiles/program.h"

#include <vector>

namespace camel::runtime {
class GCGraph;
class Program;
struct ResourceOwner;
}
namespace camel::core::context {
class Context;
}

namespace camel::tiles {
Program compileRegionTemplate(
    Function *function, camel::facts::Store &facts, camel::core::context::Context &context,
    std::span<core::type::Type *const> parameterTypes = {});
void bindRegionArguments(
    Program &program, const std::vector<Argument> &arguments, camel::facts::Store &facts);
Program prepareProgram(
    Function *function, const std::vector<Argument> &arguments, camel::facts::Store &facts,
    camel::core::context::Context &context, bool staticRegion = false);
// Per-thread diagnostic for contract tests; never emits runtime output.
size_t compilationExtractions();
bool hasCompiledScope(Function *function, camel::facts::Store &facts);
bool canCompileRegionTemplate(Function *function, camel::facts::Store &facts);
void markShapeParameters(
    Function *function, camel::facts::Store &facts, std::vector<size_t> positions);
std::vector<size_t> shapeParameters(Function *function, camel::facts::Store &facts);
void markQueuedRegion(Function *function, camel::facts::Store &facts);
bool isQueuedRegion(Function *function, camel::facts::Store &facts);
/// The graph object each graph the owner holds as its current version, keyed by itself: the
/// seed for following a sequence of commits from the versions of the owner to the versions the
/// last commit delivered.
camel::runtime::CommittedGraphs trackGraphs(const camel::runtime::ResourceOwner &graphs);
/// Advances `tracked` by one commit handoff, so every tracked graph whose current version the
/// commit replaced names the delivered version.
void advanceTrackedGraphs(
    camel::runtime::CommittedGraphs &tracked, const camel::runtime::CommittedGraphs &moved);
/// The graph objects of `tracked` whose current version the owner holds, keyed by the version
/// they started as. A graph that ended as the version it started as has no entry.
camel::runtime::CommittedGraphs deliveredGraphs(
    const camel::runtime::CommittedGraphs &tracked, const camel::runtime::ResourceOwner &graphs);
/// Carries the whole-graph facts a region scope is known by -- its compiled template, its host
/// shape parameters and whether it is queued -- from each graph version in `moved` to the version
/// the commit delivered, when the two versions have the same content (`runtime::sameContent`).
/// A delivered version whose content changed gets none of them; they describe the old content and
/// are recomputed when the new content is used. The old graph keeps its facts: the old program and
/// function values made in it still read them.
void carryTargetFacts(camel::facts::Store &facts, const camel::runtime::CommittedGraphs &moved);
} // namespace camel::tiles
