// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Own static scope artifacts in the core fact store and bind invocation inputs.

#include "tiles/internal/compiled_scope.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/facts/facts.h"
#include "camel/facts/registration.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"
#include "camel/runtime/resources.h"
#include "src/stdlib/tensor/ops/support.h"
#include "tiles/device.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/lowering.h"

#include <unordered_set>

namespace camel::tiles {
namespace rt = runtime;
namespace {
// This is an in-process CUDA-policy artifact, not a second semantic identity.
// Graph id/revision and the declaration epoch are supplied by the fact store.
// Changing the lowering policy must change this hash; device-specific machine
// compilation remains in the backend's context-local source cache.
constexpr uint64_t compiledScopeTarget = 0x74696c6573000004ULL;
struct InvocationTemplate {
    // Interned, non-GC types. The graph owns one most-recent concrete signature.
    std::vector<core::type::Type *> parameters;
    Program program;
};
} // namespace

CAMEL_FACT_KIND(
    camel::tiles, compiledScopeKind,
    ::camel::facts::registerKind<std::shared_ptr<const Program>>(
        ::camel::facts::Kind<std::shared_ptr<const Program>>{
            .key               = "tiles.compiled_scope",
            .owner             = "tiles",
            .cls               = ::camel::facts::Class::Target,
            .scope             = ::camel::facts::Scope::Graph,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .perObject         = true,
            .readsDeclarations = true,
            .print             = [](const std::shared_ptr<const Program> &program) {
                return "compiled CUDA template: " + std::to_string(program->nodes.size()) +
                       " values";
            }}));

CAMEL_FACT_KIND(
    camel::tiles, invocationTemplateKind,
    ::camel::facts::registerKind<std::shared_ptr<const InvocationTemplate>>(
        ::camel::facts::Kind<std::shared_ptr<const InvocationTemplate>>{
            .key               = "tiles.invocation_template",
            .owner             = "tiles",
            .cls               = ::camel::facts::Class::Target,
            .scope             = ::camel::facts::Scope::Graph,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .perObject         = true,
            .readsDeclarations = true,
            .print             = [](const std::shared_ptr<const InvocationTemplate> &entry) {
                return "concrete CUDA template: " + std::to_string(entry->program.nodes.size()) +
                       " values";
            }}));

CAMEL_FACT_KIND(
    camel::tiles, queuedRegionKind,
    ::camel::facts::registerKind<bool>(::camel::facts::Kind<bool>{
        .key               = "tiles.queued_region",
        .owner             = "tiles",
        .cls               = ::camel::facts::Class::Target,
        .scope             = ::camel::facts::Scope::Graph,
        .dependence        = ::camel::facts::Dependence::Anchors,
        .readsDeclarations = true,
        .print             = [](bool queued) { return queued ? "queued" : "synchronous"; }}));

CAMEL_FACT_KIND(
    camel::tiles, shapeParametersKind,
    ::camel::facts::registerKind<std::vector<size_t>>(::camel::facts::Kind<std::vector<size_t>>{
        .key               = "tiles.shape_parameters",
        .owner             = "tiles",
        .cls               = ::camel::facts::Class::Target,
        .scope             = ::camel::facts::Scope::Graph,
        .dependence        = ::camel::facts::Dependence::Anchors,
        .readsDeclarations = true,
        .print             = [](const std::vector<size_t> &positions) {
            return std::to_string(positions.size()) + " host shape parameters";
        }}));

namespace {
std::vector<core::type::Type *> invocationParameterTypes(const std::vector<Argument> &arguments) {
    using namespace core::type;
    std::vector<Type *> types;
    types.reserve(arguments.size());
    for (const auto &argument : arguments) {
        Type *type = argument.type;
        if (deviceArrayType(type)) {
            const auto *array = core::rtdata::fromSlot<Array *>(argument.value);
            if (!array || (array->dtype() != TypeCode::Float32 && array->dtype() != TypeCode::Bool))
                return {};
            type = tensor::ops::tensorOf(array->dtype(), tensor::knownShape(array->shapeVector()));
        } else {
            if (const auto *device = asDeviceType(type)) {
                type = device->hostType();
                const auto *wrapper =
                    core::rtdata::fromSlot<core::rtdata::ForeignResourceObject *>(argument.value);
                if (!wrapper || wrapper->disposed() || !deviceScalarDType(type))
                    return {};
                const auto &value = *wrapper->resourceAs<std::shared_ptr<DeviceValue>>();
                if (!value || !value->shape.empty() || value->dtype != *deviceScalarDType(type))
                    return {};
            }
            if (!type || (type->code() != TypeCode::Float32 && type->code() != TypeCode::Float64))
                return {};
        }
        types.push_back(type);
    }
    return types;
}

camel::facts::Anchor targetAnchor(Function *function) {
    return camel::facts::Anchor{function->graph(), camel::facts::kWholeGraph};
}
} // namespace

rt::CommittedGraphs trackGraphs(const rt::ResourceOwner &graphs) {
    rt::CommittedGraphs tracked;
    for (const rt::GCGraph *graph : rt::ownerGraphs(graphs))
        tracked.emplace(graph, const_cast<rt::GCGraph *>(graph));
    return tracked;
}

void advanceTrackedGraphs(rt::CommittedGraphs &tracked, const rt::CommittedGraphs &moved) {
    for (const auto &[from, to] : moved) {
        bool found = false;
        for (auto &entry : tracked) {
            if (entry.second == from) {
                entry.second = to;
                found        = true;
            }
        }
        if (!found)
            tracked.emplace(from, to);
    }
}

rt::CommittedGraphs
deliveredGraphs(const rt::CommittedGraphs &tracked, const rt::ResourceOwner &graphs) {
    std::unordered_set<const rt::GCGraph *> delivered;
    for (const rt::GCGraph *graph : rt::ownerGraphs(graphs))
        delivered.insert(graph);
    rt::CommittedGraphs moved;
    for (const auto &[original, current] : tracked)
        if (original != current && delivered.contains(current))
            moved.emplace(original, current);
    return moved;
}

void carryTargetFacts(camel::facts::Store &facts, const rt::CommittedGraphs &moved) {
    for (const auto &[from, to] : moved) {
        if (from == nullptr || to == nullptr || from == to)
            continue;
        if (!rt::sameContent(*from, *to))
            continue;
        const camel::facts::Anchor source{from, camel::facts::kWholeGraph};
        const camel::facts::Anchor target{to, camel::facts::kWholeGraph};
        if (auto compiled = facts.get<std::shared_ptr<const Program>>(
                compiledScopeKind(),
                source,
                compiledScopeTarget))
            facts.put(compiledScopeKind(), target, std::move(*compiled), compiledScopeTarget);
        if (auto shapes =
                facts.get<std::vector<size_t>>(shapeParametersKind(), source, compiledScopeTarget))
            facts.put(shapeParametersKind(), target, std::move(*shapes), compiledScopeTarget);
        if (auto queued = facts.get<bool>(queuedRegionKind(), source, compiledScopeTarget))
            facts.put(queuedRegionKind(), target, *queued, compiledScopeTarget);
    }
}

void markShapeParameters(
    Function *function, camel::facts::Store &facts, std::vector<size_t> positions) {
    facts.put(
        shapeParametersKind(),
        targetAnchor(function),
        std::move(positions),
        compiledScopeTarget);
}
std::vector<size_t> shapeParameters(Function *function, camel::facts::Store &facts) {
    const auto positions = facts.get<std::vector<size_t>>(
        shapeParametersKind(),
        targetAnchor(function),
        compiledScopeTarget);
    return positions ? *positions : std::vector<size_t>{};
}
bool canCompileRegionTemplate(Function *function, camel::facts::Store &facts) {
    if (!shapeParameters(function, facts).empty())
        return false;
    const auto *type = function->graph()->funcType();
    for (size_t i = 0; i < type->normTypesCount(); ++i)
        if (!supportsStaticParameter(type->normTypeAt(i)))
            return false;
    return true;
}

bool hasCompiledScope(Function *function, camel::facts::Store &facts) {
    return function && function->graph() &&
           facts.get<std::shared_ptr<const Program>>(
               compiledScopeKind(),
               targetAnchor(function),
               compiledScopeTarget) != nullptr;
}
void markQueuedRegion(Function *function, camel::facts::Store &facts) {
    facts.put(queuedRegionKind(), targetAnchor(function), true, compiledScopeTarget);
}
bool isQueuedRegion(Function *function, camel::facts::Store &facts) {
    if (!function || !function->graph())
        return false;
    const auto queued =
        facts.get<bool>(queuedRegionKind(), targetAnchor(function), compiledScopeTarget);
    return queued && *queued;
}
Program compileTypes(
    Function *function, camel::facts::Store &facts, camel::core::context::Context &context) {
    if (!function || !function->graph())
        throw std::runtime_error("expected a function graph");
    // A template cannot specialize on closure values: their owner and current
    // contents belong to the invocation, never to the graph's long-lived fact.
    if (function->tuple() && function->tuple()->size())
        throw UnsupportedComputation("type-only compilation requires a closure-free scope");
    const camel::facts::Anchor anchor = targetAnchor(function);
    if (auto cached = facts.get<std::shared_ptr<const Program>>(
            compiledScopeKind(),
            anchor,
            compiledScopeTarget))
        return **cached;
    auto program = compileRegionTemplate(function, facts, context);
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
    Function *function, const std::vector<Argument> &arguments, camel::facts::Store &facts,
    camel::core::context::Context &context, bool staticRegion) {
    if (!function || !function->graph())
        throw std::runtime_error("expected a function graph");
    // The outlined call expresses static compilation eligibility. Cache presence
    // is not that identity: another reader may already have discarded a stale fact.
    const camel::facts::Anchor anchor = targetAnchor(function);
    if ((function->tuple() && function->tuple()->size()) ||
        !shapeParameters(function, facts).empty())
        return compile(function, arguments, facts, context);
    auto cached = facts.get<std::shared_ptr<const Program>>(
        compiledScopeKind(),
        anchor,
        compiledScopeTarget);
    if (!cached && !staticRegion) {
        // A declared open shape can still recur. Compile only from exact runtime types;
        // captures, host index values and aggregate arguments use the ordinary extractor.
        auto types = isQueuedRegion(function, facts) ? invocationParameterTypes(arguments)
                                                     : std::vector<core::type::Type *>{};
        if (!types.empty()) {
            auto prior = facts.get<std::shared_ptr<const InvocationTemplate>>(
                invocationTemplateKind(),
                anchor,
                compiledScopeTarget);
            if (prior && (*prior)->parameters == types) {
                auto program = (*prior)->program;
                bindRegionArguments(program, arguments, facts);
                return program;
            }
            std::optional<Program> unbound;
            try {
                unbound = compileRegionTemplate(function, facts, context, types);
            } catch (const std::runtime_error &) {
                // A shape-only probe cannot diagnose an invocation. The ordinary extraction
                // below validates its live arguments and reports the original source fault.
            }
            if (unbound) {
                auto program = *unbound;
                bindRegionArguments(program, arguments, facts);
                facts.put(
                    invocationTemplateKind(),
                    anchor,
                    std::make_shared<const InvocationTemplate>(
                        std::move(types),
                        std::move(*unbound)),
                    compiledScopeTarget);
                return program;
            }
        }
        return compile(function, arguments, facts, context);
    }
    Program program = cached ? **cached : compileTypes(function, facts, context);
    bindRegionArguments(program, arguments, facts);
    return program;
}
} // namespace camel::tiles
