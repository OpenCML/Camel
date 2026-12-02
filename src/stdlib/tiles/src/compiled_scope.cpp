// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Own static scope artifacts in the core fact store and bind invocation inputs.

#include "tiles/internal/compiled_scope.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/runtime/facts.h"
#include "camel/runtime/graph.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/lowering.h"

namespace camel::tiles {
namespace rt = runtime;
namespace {
// This is an in-process CUDA-policy artifact, not a second semantic identity.
// Graph id/revision and the declaration epoch are supplied by FactStore.
// Changing the lowering policy must change this hash; device-specific machine
// compilation remains in the backend's context-local source cache.
constexpr uint64_t compiledScopeTarget = 0x74696c6573000004ULL;
rt::fact::KindId compiledScopeKind() {
    static const auto kind = rt::fact::registerKind<std::shared_ptr<const Program>>(
        {.key               = "tiles.compiled_scope",
         .owner             = "tiles",
         .cls               = rt::fact::FactClass::Target,
         .scope             = rt::fact::Scope::Graph,
         .readsDeclarations = true,
         .print             = [](const std::shared_ptr<const Program> &program) {
             return "compiled CUDA template: " + std::to_string(program->nodes.size()) + " values";
         }});
    return kind;
}
rt::fact::KindId queuedRegionKind() {
    static const auto kind = rt::fact::registerKind<bool>(
        {.key   = "tiles.queued_region",
         .owner = "tiles",
         .cls   = rt::fact::FactClass::Target,
         .scope = rt::fact::Scope::Graph,
         .print = [](bool queued) { return queued ? "queued" : "synchronous"; }});
    return kind;
}
rt::fact::KindId shapeParametersKind() {
    static const auto kind = rt::fact::registerKind<std::vector<size_t>>(
        {.key   = "tiles.shape_parameters",
         .owner = "tiles",
         .cls   = rt::fact::FactClass::Target,
         .scope = rt::fact::Scope::Graph,
         .print = [](const std::vector<size_t> &positions) {
             return std::to_string(positions.size()) + " host shape parameters";
         }});
    return kind;
}
} // namespace
void markShapeParameters(
    Function *function, rt::fact::FactStore &facts, std::vector<size_t> positions) {
    facts.put(
        shapeParametersKind(),
        rt::fact::Anchor{function->program(), function->graph()},
        std::move(positions),
        compiledScopeTarget);
}
std::vector<size_t> shapeParameters(Function *function, rt::fact::FactStore &facts) {
    const auto positions = facts.get<std::vector<size_t>>(
        shapeParametersKind(),
        rt::fact::Anchor{function->program(), function->graph()},
        compiledScopeTarget);
    return positions ? *positions : std::vector<size_t>{};
}
bool canCompileRegionTemplate(Function *function, rt::fact::FactStore &facts) {
    if (!shapeParameters(function, facts).empty())
        return false;
    const auto *type = function->graph()->funcType();
    for (size_t i = 0; i < type->normTypesCount(); ++i)
        if (!supportsStaticParameter(type->normTypeAt(i)))
            return false;
    return true;
}

bool hasCompiledScope(Function *function, rt::fact::FactStore &facts) {
    return function && function->graph() &&
           facts.get<std::shared_ptr<const Program>>(
               compiledScopeKind(),
               rt::fact::Anchor{function->program(), function->graph()},
               compiledScopeTarget) != nullptr;
}
void markQueuedRegion(Function *function, rt::fact::FactStore &facts) {
    facts.put(
        queuedRegionKind(),
        rt::fact::Anchor{function->program(), function->graph()},
        true,
        compiledScopeTarget);
}
bool isQueuedRegion(Function *function, rt::fact::FactStore &facts) {
    if (!function || !function->graph())
        return false;
    const auto queued = facts.get<bool>(
        queuedRegionKind(),
        rt::fact::Anchor{function->program(), function->graph()},
        compiledScopeTarget);
    return queued && *queued;
}
Program compileTypes(Function *function, rt::fact::FactStore &facts) {
    if (!function || !function->graph())
        throw std::runtime_error("expected a function graph");
    // A template cannot specialize on closure values: their owner and current
    // contents belong to the invocation, never to the graph's long-lived fact.
    if (function->tuple() && function->tuple()->size())
        throw UnsupportedComputation("type-only compilation requires a closure-free scope");
    const rt::fact::Anchor anchor{function->program(), function->graph()};
    if (auto cached = facts.get<std::shared_ptr<const Program>>(
            compiledScopeKind(),
            anchor,
            compiledScopeTarget))
        return **cached;
    auto program = compileRegionTemplate(function, facts);
    for (const auto &node : program.nodes)
        if (node.resident)
            throw std::runtime_error("compiled scope template retains a resident input");
    for (auto input : program.parameterInputs) {
        const auto &node = program.nodes.at(input);
        if (hostData(node))
            throw std::runtime_error("compiled scope template retains invocation data");
    }
    facts.put(
        compiledScopeKind(),
        anchor,
        std::make_shared<const Program>(program),
        compiledScopeTarget);
    return program;
}
Program prepareProgram(
    Function *function, const std::vector<Argument> &arguments, rt::fact::FactStore &facts,
    bool staticRegion) {
    if (!function || !function->graph())
        throw std::runtime_error("expected a function graph");
    // The outlined call expresses static compilation eligibility. Cache presence
    // is not that identity: another reader may already have discarded a stale fact.
    const rt::fact::Anchor anchor{function->program(), function->graph()};
    if ((function->tuple() && function->tuple()->size()) ||
        !shapeParameters(function, facts).empty())
        return compile(function, arguments, facts);
    auto cached = facts.get<std::shared_ptr<const Program>>(
        compiledScopeKind(),
        anchor,
        compiledScopeTarget);
    if (!cached && !staticRegion)
        return compile(function, arguments, facts);
    Program program = cached ? **cached : compileTypes(function, facts);
    bindRegionArguments(program, arguments, facts);
    return program;
}
} // namespace camel::tiles
