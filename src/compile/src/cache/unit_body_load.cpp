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
#include <unordered_set>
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
    std::span<const std::uint32_t> originIds, bool requireUnitRootInProgram,
    std::span<const UnitBodyInstancePlacement> instancePlacements) {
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

    // A body stores segment 0 (its declared graphs) and then segment 1 (its instance graphs), each
    // numbered from 0 without gaps. What segment a graph is in decides its program number: a
    // declared graph lands at the unit's base plus its ordinal, an instance graph at the number its
    // placement names -- the instance table gives an instance one number in a program, shared by
    // every unit that asks for it.
    std::size_t declaredCount = 0;
    std::size_t instanceCount = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const UnitBodyGraph &graph = body.graphs[i];
        if (graph.segment >= body.segmentCount) {
            return refuse(
                std::format(
                    "the body's graph {} names segment {} and the body has {} segment(s)",
                    i,
                    graph.segment,
                    body.segmentCount));
        }
        if (graph.segment == 0) {
            if (instanceCount != 0) {
                return refuse(
                    std::format(
                        "the body's graph {} is on segment 0 after a graph of segment 1: a body "
                        "stores its declared graphs and then its instance graphs",
                        i));
            }
            if (graph.localId != declaredCount) {
                return refuse(
                    std::format(
                        "the body's graph {} has local id {}; segment 0 numbers its graphs 0..{} "
                        "in "
                        "order",
                        i,
                        graph.localId,
                        declaredCount == 0 ? 0 : declaredCount - 1));
            }
            ++declaredCount;
        } else if (graph.segment == 1) {
            if (graph.localId != instanceCount) {
                return refuse(
                    std::format(
                        "the body's graph {} has local id {}; segment 1 numbers its graphs 0..{} "
                        "in "
                        "order",
                        i,
                        graph.localId,
                        instanceCount == 0 ? 0 : instanceCount - 1));
            }
            ++instanceCount;
        } else {
            return refuse(
                std::format(
                    "the body's graph {} names segment {}; a body holds at most its declared "
                    "graphs and its instance graphs",
                    i,
                    graph.segment));
        }
    }
    if (declaredCount != 0 &&
        first + declaredCount - 1 > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the unit's declared graph range runs past the program's graph numbers");
    }
    if (instancePlacements.size() != instanceCount) {
        return refuse(
            std::format(
                "the body holds {} instance graph(s) and the caller gave {} placement(s)",
                instanceCount,
                instancePlacements.size()));
    }

    // The program number each graph takes. No two graphs of the body take one number: the declared
    // graphs are one stretch from the base, and an instance's number is its own even when another
    // unit's copy of the same instance already holds it.
    std::vector<GraphId> numbers(count, kInvalidGraphId);
    {
        std::unordered_set<std::uint32_t> taken;
        for (std::size_t i = 0; i < count; ++i) {
            const UnitBodyGraph &graph = body.graphs[i];
            std::uint32_t number       = 0;
            if (graph.segment == 0) {
                number = static_cast<std::uint32_t>(first + graph.localId);
            } else {
                number = instancePlacements[graph.localId].programGraphNumber;
                if (number == 0) {
                    return refuse(
                        std::format(
                            "the body's instance graph {} has no program number",
                            graph.localId));
                }
            }
            if (!taken.insert(number).second) {
                return refuse(
                    std::format(
                        "the body's graph {} and another of its graphs take program number {}",
                        i,
                        number));
            }
            numbers[i] = static_cast<GraphId>(number);
        }
    }
    // A declared graph's number must be free: it is the slot the unit's declarations reserved. An
    // instance's number is free when the body's graph is bound there, and held when the same
    // instance is already the program's: the copy the program holds is the instance, so the body's
    // graph is not bound a second time.
    for (std::size_t i = 0; i < count; ++i) {
        const UnitBodyGraph &graph = body.graphs[i];
        const GraphId number       = numbers[i];
        if (graph.segment == 0) {
            if (program.graph(number) != nullptr) {
                return refuse(
                    std::format(
                        "the target program already holds graph {}",
                        camel::runtime::toValue(number)));
            }
            continue;
        }
        const bool held    = instancePlacements[graph.localId].held;
        const bool present = program.graph(number) != nullptr;
        if (held && !present) {
            return refuse(
                std::format(
                    "the body's instance graph {} is held at program graph {}, and the target "
                    "program holds no graph there",
                    graph.localId,
                    camel::runtime::toValue(number)));
        }
        if (!held && present) {
            return refuse(
                std::format(
                    "the target program already holds graph {}, and the body's instance graph {} "
                    "was not placed on it",
                    camel::runtime::toValue(number),
                    graph.localId));
        }
    }

    // The program number a callee of the body's own unit lands on: a declared graph at the base
    // plus its ordinal, an instance graph at the number its placement gave it.
    const auto ownNumber = [&](const UnitBodyCallee &callee) -> GraphId {
        if (callee.segment == 0) {
            return callee.localId < declaredCount ? static_cast<GraphId>(first + callee.localId)
                                                  : kInvalidGraphId;
        }
        if (callee.segment == 1 && callee.localId < instanceCount) {
            return static_cast<GraphId>(instancePlacements[callee.localId].programGraphNumber);
        }
        return kInvalidGraphId;
    };
    for (std::size_t i = 0; i < count; ++i) {
        const UnitBodyGraph &graph = body.graphs[i];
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
                if (ownNumber(callee) == kInvalidGraphId) {
                    return refuse(
                        std::format(
                            "the body's graph {} calls its own graph {} of segment {} and the "
                            "body has no such graph",
                            i,
                            callee.localId,
                            callee.segment));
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
                const GraphId expected = ownNumber(callee);
                if (expected == kInvalidGraphId) {
                    return refuse(
                        std::format(
                            "the body's graph {} calls its own graph {} of segment {} and the "
                            "body has no such graph",
                            i,
                            callee.localId,
                            callee.segment));
                }
                if (target.moduleKey != body.unit || target.localId != callee.localId ||
                    target.programGraphNumber != camel::runtime::toValue(expected)) {
                    return refuse(
                        std::format(
                            "the body's graph {} names its own graph {} of segment {} and the "
                            "caller resolved unit '{}' graph {} as program graph {}",
                            i,
                            callee.localId,
                            callee.segment,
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
                refs[i].push_back(ownNumber(callee));
                refNames[i].push_back(camel::core::kEmptySym);
            } else {
                refs[i].push_back(static_cast<GraphId>(resolvedCallees[i][j].programGraphNumber));
                refNames[i].push_back(camel::core::kEmptySym);
            }
        }
    }

    // A block names a graph of its own unit by its unit-local id, the index in the body's graph
    // list: segment 0 first, then segment 1. That is the same order `numbers` is in.
    auto resolveLocal = [&numbers](std::uint32_t localId) -> GraphId {
        if (localId >= numbers.size()) {
            return kInvalidGraphId;
        }
        return numbers[localId];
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
        if (body.graphs[i].segment == 1 && instancePlacements[body.graphs[i].localId].held) {
            // The program already holds the instance's graph: the body's copy is the same instance,
            // so the graph the program holds is what this body's graph is.
            result.graphs[i] = program.graph(numbers[i]);
            continue;
        }
        GraphBlockLoadContext context;
        context.program             = &program;
        context.id                  = numbers[i];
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
    // caller resolved from other units. A by-name entry holds no graph and stays as it is. A held
    // instance's graph is the program's already: its references were resolved when it was loaded or
    // built, and this body's copy of its callee list does not name them.
    for (std::size_t i = 0; i < count; ++i) {
        if (body.graphs[i].segment == 1 && instancePlacements[body.graphs[i].localId].held) {
            continue;
        }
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