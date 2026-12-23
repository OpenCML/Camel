// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/cache/unit_body_load.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/stable.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_block.h"
#include "camel/runtime/program.h"
#include "runtime/graph_build.h"

#include <cstdint>
#include <exception>
#include <format>
#include <limits>
#include <span>
#include <vector>

namespace camel::compile::cache {
namespace {

using camel::runtime::GCGraph;
using camel::runtime::GraphBlockLoad;
using camel::runtime::GraphBlockLoadContext;
using camel::runtime::GraphId;
using camel::runtime::kInvalidGraphId;
using camel::runtime::Program;

UnitBodyLoadResult refuse(std::string detail) {
    UnitBodyLoadResult result;
    result.detail = std::move(detail);
    return result;
}

} // namespace

UnitBodyLoadResult loadUnitBodyIntoProgram(
    const UnitBody &body, GraphId firstGraphId, Program &program, GraphId unitRoot,
    std::span<const std::vector<UnitBodyCalleeTarget>> resolvedCallees,
    const camel::core::type::StableTypeContext *typeContext,
    std::span<const std::uint32_t> originIds, bool requireUnitRootInProgram) {
    if (!camel::runtime::isValid(firstGraphId)) {
        return refuse("no first graph number was given");
    }
    if (!body.graphs.empty() && !resolvedCallees.empty() &&
        resolvedCallees.size() != body.graphs.size()) {
        return refuse(
            std::format(
                "the body holds {} graph(s) and the caller resolved {} callee table(s)",
                body.graphs.size(),
                resolvedCallees.size()));
    }
    if (body.graphs.empty()) {
        return refuse("the body holds no graphs");
    }
    if (requireUnitRootInProgram && camel::runtime::isValid(unitRoot) &&
        program.graph(unitRoot) == nullptr) {
        return refuse(
            std::format(
                "the unit root {} is not a graph of the target program",
                camel::runtime::toValue(unitRoot)));
    }
    const std::size_t count = body.graphs.size();
    if (count > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the body holds more graphs than a program number can name");
    }
    const std::uint64_t first = camel::runtime::toValue(firstGraphId);
    if (first + count - 1 > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the unit's graph range runs past the program's graph numbers");
    }

    for (std::size_t i = 0; i < count; ++i) {
        const UnitBodyGraph &graph = body.graphs[i];
        if (graph.localId != i) {
            return refuse(
                std::format(
                    "the body's graph {} has local id {}; a body numbers its graphs 0..{} in order",
                    i,
                    graph.localId,
                    count - 1));
        }
        if (graph.segment >= body.segmentCount) {
            return refuse(
                std::format(
                    "the body's graph {} names segment {} and the body has {} segment(s)",
                    i,
                    graph.segment,
                    body.segmentCount));
        }
        if (!resolvedCallees.empty() && resolvedCallees[i].size() != graph.callees.size()) {
            return refuse(
                std::format(
                    "the body's graph {} has {} callee(s) and the caller resolved {} target(s)",
                    i,
                    graph.callees.size(),
                    resolvedCallees[i].size()));
        }
        for (std::size_t j = 0; j < graph.callees.size(); ++j) {
            const UnitBodyCallee &callee = graph.callees[j];
            if (!callee.name.empty()) {
                if (!resolvedCallees.empty()) {
                    const UnitBodyCalleeTarget &target = resolvedCallees[i][j];
                    if (!target.named || target.name != callee.name) {
                        return refuse(
                            std::format(
                                "the body's graph {} names callee {} by name and the caller "
                                "resolved it differently",
                                i,
                                j));
                    }
                }
                continue;
            }
            if (resolvedCallees.empty()) {
                if (callee.external) {
                    return refuse(
                        std::format(
                            "the body's graph {} calls unit '{}' graph {} and the caller resolved "
                            "no targets for it",
                            i,
                            callee.moduleKey,
                            callee.localId));
                }
                if (callee.localId >= count) {
                    return refuse(
                        std::format(
                            "the body's graph {} calls local graph {} and the body has {} graph(s)",
                            i,
                            callee.localId,
                            count));
                }
                continue;
            }
            const UnitBodyCalleeTarget &target = resolvedCallees[i][j];
            const std::uint64_t targetNumber   = target.programGraphNumber;
            if (targetNumber == 0) {
                return refuse(
                    std::format("the body's graph {} names callee {} as no program graph", i, j));
            }
            if (callee.external) {
                if (target.moduleKey != callee.moduleKey || target.localId != callee.localId) {
                    return refuse(
                        std::format(
                            "the body's graph {} names unit '{}' graph {} and the caller resolved "
                            "unit '{}' graph {}",
                            i,
                            callee.moduleKey,
                            callee.localId,
                            target.moduleKey,
                            target.localId));
                }
            } else {
                const GraphId expected = static_cast<GraphId>(first + callee.localId);
                if (target.moduleKey != body.unit || target.localId != callee.localId ||
                    target.programGraphNumber != camel::runtime::toValue(expected)) {
                    return refuse(
                        std::format(
                            "the body's graph {} names its own graph {} and the caller resolved "
                            "unit '{}' graph {} as program graph {}",
                            i,
                            callee.localId,
                            target.moduleKey,
                            target.localId,
                            targetNumber));
                }
            }
        }
    }

    std::vector<std::vector<GraphId>> refs(count);
    std::vector<std::vector<camel::core::SymId>> refNames(count);
    for (std::size_t i = 0; i < count; ++i) {
        refs[i].reserve(body.graphs[i].callees.size());
        refNames[i].reserve(body.graphs[i].callees.size());
        for (std::size_t j = 0; j < body.graphs[i].callees.size(); ++j) {
            const UnitBodyCallee &callee = body.graphs[i].callees[j];
            if (!callee.name.empty()) {
                refs[i].push_back(kInvalidGraphId);
                refNames[i].push_back(camel::core::internSymbol(callee.name));
            } else if (resolvedCallees.empty()) {
                refs[i].push_back(static_cast<GraphId>(first + callee.localId));
                refNames[i].push_back(camel::core::kEmptySym);
            } else {
                refs[i].push_back(static_cast<GraphId>(resolvedCallees[i][j].programGraphNumber));
                refNames[i].push_back(camel::core::kEmptySym);
            }
        }
    }

    auto resolveLocal = [first, count](std::uint32_t localId) -> GraphId {
        if (localId >= count) {
            return kInvalidGraphId;
        }
        return static_cast<GraphId>(first + localId);
    };

    // The operator table belongs to the body: a block names its operators by the table's local
    // indices, and each URI is interned to the operator id this process has registered for it. A
    // URI the program has no registration for refuses the load, so the unit compiles from source.
    std::vector<std::uint32_t> operatorIds;
    operatorIds.reserve(body.operatorTable.size());
    for (std::size_t i = 0; i < body.operatorTable.size(); ++i) {
        const auto id = camel::core::OperatorTable::instance().lookup(body.operatorTable[i]);
        if (!id.has_value()) {
            return refuse(
                std::format(
                    "the body's operator table entry {} names '{}', which this program has not "
                    "registered",
                    i + 1,
                    body.operatorTable[i]));
        }
        operatorIds.push_back(*id);
    }

    // The type table belongs to the body, not to a graph: intern it once, in entry order, and
    // hand every block the same local-index-to-TypeId map. Index 0 is no type and holds 0.
    std::vector<camel::core::type::TypeId> typeIds;
    typeIds.reserve(body.typeTable.size() + 1);
    typeIds.push_back(0);
    for (std::size_t i = 0; i < body.typeTable.size(); ++i) {
        camel::core::type::TypeId id = 0;
        std::string why;
        if (!camel::core::type::internStableType(body.typeTable[i], id, why, typeContext) ||
            id == 0) {
            return refuse(
                std::format(
                    "the body's type table entry {} cannot be read: {}",
                    i + 1,
                    why.empty() ? "the description names no type" : why));
        }
        typeIds.push_back(id);
    }

    UnitBodyLoadResult result;
    result.graphs.resize(count, nullptr);
    for (std::size_t i = 0; i < count; ++i) {
        GraphBlockLoadContext context;
        context.program             = &program;
        context.id                  = static_cast<GraphId>(first + i);
        context.refs                = std::span<const GraphId>(refs[i].data(), refs[i].size());
        context.refNames =
            std::span<const camel::core::SymId>(refNames[i].data(), refNames[i].size());
        context.resolveLocal        = resolveLocal;
        context.unitRoot            = unitRoot;
        context.typeTable =
            std::span<const camel::core::type::TypeId>(typeIds.data(), typeIds.size());
        context.operatorTable =
            std::span<const std::uint32_t>(operatorIds.data(), operatorIds.size());
        // A unit body's blocks name operators by their local indices in the body's operator table,
        // and the loader reads them that way whatever the table holds. An empty table holds no
        // operator, so a block that names an operator node is refused: the writer always writes the
        // table beside the blocks that use it. A bare block, whose ids are its writer's own, is
        // loaded by the entry that owns them and leaves `operatorsFromBody` false.
        context.operatorsFromBody = true;
        // A body with an origin table carries origin maps for its graphs; a body written before
        // the table existed has none and keeps the graph format's origin-free load. A caller that
        // passes ids for a body with no origins still binds the empty maps.
        context.originsFromBody     = !body.origins.empty() || !originIds.empty();
        context.originIds           = originIds;
        context.nodeOrigins         = body.graphs[i].nodeOrigins;
        context.regionOrigins       = body.graphs[i].regionOrigins;
        const GraphBlockLoad loaded = camel::runtime::loadGraphBlock(body.graphs[i].block, context);
        if (!loaded.loaded) {
            return refuse(std::format("the body's graph {}: {}", i, loaded.detail));
        }
        result.graphs[i] = loaded.graph;
    }

    // A by-value entry of a graph's reference table holds the target graph, and a target the
    // unit binds later is not there when the block is built: the resolver answers null for it.
    // Bind those entries once every graph of the unit is bound -- and before the checks that read
    // them -- from the target program's table, which holds the unit's graphs and the ones the
    // caller resolved from other units. A by-name entry holds no graph and stays as it is.
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t j = 0; j < refs[i].size(); ++j) {
            if (refNames[i][j] != camel::core::kEmptySym) {
                continue;
            }
            GCGraph *target = program.graph(refs[i][j]);
            if (target != nullptr) {
                camel::runtime::GCGraphBuildAccess::bindReference(result.graphs[i], j, target);
            }
        }
    }

    // The call and edge checks read the callees, so they run after every graph of the unit is
    // bound. A failure here names the graph the validator reported.
    for (std::size_t i = 0; i < count; ++i) {
        GCGraph *graph = result.graphs[i];
        try {
            camel::runtime::validateRuntimeGraphPayload(program, graph);
            camel::runtime::validateRuntimeGraphCalls(program, graph);
            camel::runtime::validateRuntimeGraphPortTypes(program, graph);
        } catch (const std::exception &error) {
            return refuse(std::format("the body's graph {}: {}", i, error.what()));
        }
    }

    result.loaded = true;
    return result;
}

} // namespace camel::compile::cache