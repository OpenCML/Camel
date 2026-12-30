// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/cache/unit_body_load.h"

#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/stable.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_block.h"
#include "camel/runtime/program.h"
#include "runtime/graph_build.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_set>
#include <utility>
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

constexpr std::size_t kNoOwner = static_cast<std::size_t>(-1);

} // namespace

UnitBodyLoadResult loadUnitBodyIntoProgram(
    const UnitBody &body, GraphId firstGraphId, Program &program, GraphId unitRoot,
    std::span<const std::vector<UnitBodyCalleeTarget>> resolvedCallees,
    const camel::core::type::StableTypeContext *typeContext,
    std::span<const std::uint32_t> originIds, bool requireUnitRootInProgram,
    std::span<const UnitBodyInstancePlacement> instancePlacements,
    std::span<const std::uint32_t> nestedGraphNumbers,
    const camel::runtime::EnvTable *functionTable,
    std::function<std::optional<std::uint32_t>(std::string_view)> envNameNumber) {
    if (!camel::runtime::isValid(firstGraphId)) {
        return refuse("no first graph number was given");
    }
    if (body.graphs.empty()) {
        return refuse("the body holds no graphs");
    }
    // The graphs in unit-local order: the top-level graphs first (declared then instance), then
    // the nested graphs in pre-order, as the body reader numbers them. A nested graph lives in its
    // owner's `nested` list; its flat number is what its block references, a callee's (owner,
    // ordinal) pair and the caller's nested number list all agree on.
    const std::size_t topCount = body.graphs.size();
    std::vector<UnitBodyFlatGraph> order;
    std::string orderDetail;
    if (!flatGraphsOf(body, order, orderDetail)) {
        return refuse("the body nests graphs deeper than this format carries");
    }
    std::vector<const UnitBodyGraph *> flat;
    std::vector<std::size_t> flatOwner;
    std::vector<std::uint32_t> flatOrdinal;
    flat.reserve(order.size());
    flatOwner.reserve(order.size());
    flatOrdinal.reserve(order.size());
    for (const UnitBodyFlatGraph &one : order) {
        flat.push_back(one.graph);
        flatOwner.push_back(one.owner < 0 ? kNoOwner : static_cast<std::size_t>(one.owner));
        flatOrdinal.push_back(one.ordinal);
    }
    const std::vector<std::vector<std::size_t>> nestedFlatIds = nestedFlatIdsOf(order);
    const std::size_t totalCount  = flat.size();
    const std::size_t nestedCount = totalCount - topCount;
    if (!resolvedCallees.empty() && resolvedCallees.size() != totalCount) {
        return refuse(
            std::format(
                "the body holds {} graph(s) and the caller resolved {} callee table(s)",
                totalCount,
                resolvedCallees.size()));
    }
    if (requireUnitRootInProgram && camel::runtime::isValid(unitRoot) &&
        program.graph(unitRoot) == nullptr) {
        return refuse(
            std::format(
                "the unit root {} is not a graph of the target program",
                camel::runtime::toValue(unitRoot)));
    }
    if (totalCount > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the body holds more graphs than a program number can name");
    }
    const std::uint64_t first = camel::runtime::toValue(firstGraphId);

    // A body stores segment 0 (its declared graphs) and then segment 1 (its instance graphs), each
    // numbered from 0 without gaps. What segment a graph is in decides its program number: a
    // declared graph lands at the unit's base plus its ordinal, an instance graph at the number its
    // placement names -- the instance table gives an instance one number in a program, shared by
    // every unit that asks for it. A nested graph is neither: the caller places it.
    std::size_t declaredCount = 0;
    std::size_t instanceCount = 0;
    for (std::size_t i = 0; i < topCount; ++i) {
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
    if (nestedGraphNumbers.size() != nestedCount) {
        return refuse(
            std::format(
                "the body holds {} nested graph(s) and the caller gave {} number(s)",
                nestedCount,
                nestedGraphNumbers.size()));
    }

    // The program number each graph takes. No two graphs of the body take one number: the declared
    // graphs are one stretch from the base, an instance's number is its own even when another
    // unit's copy of the same instance already holds it, and a nested graph takes the number the
    // caller placed it at. A nested graph under an instance the program already holds is not
    // loaded: the held graph keeps the graphs written inside it, and the body's copies are skipped.
    std::vector<GraphId> numbers(totalCount, kInvalidGraphId);
    std::vector<bool> skipped(totalCount, false);
    {
        std::unordered_set<std::uint32_t> taken;
        for (std::size_t i = 0; i < topCount; ++i) {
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
        for (std::size_t i = topCount; i < totalCount; ++i) {
            const std::size_t owner = flatOwner[i];
            bool underHeld          = false;
            if (owner < topCount) {
                underHeld = body.graphs[owner].segment == 1 &&
                            instancePlacements[body.graphs[owner].localId].held;
            } else {
                underHeld = skipped[owner];
            }
            if (underHeld) {
                skipped[i] = true;
                continue;
            }
            const std::uint32_t number = nestedGraphNumbers[i - topCount];
            if (number == 0) {
                return refuse(
                    std::format(
                        "the body's nested graph {} of graph {} has no program number",
                        flatOrdinal[i],
                        owner));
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
    // graph is not bound a second time. A nested graph takes a number the caller allocated, so the
    // program must not hold a graph there.
    for (std::size_t i = 0; i < topCount; ++i) {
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
    for (std::size_t i = topCount; i < totalCount; ++i) {
        if (skipped[i]) {
            continue;
        }
        const GraphId number = numbers[i];
        if (program.graph(number) != nullptr) {
            return refuse(
                std::format(
                    "the target program already holds graph {}, and the body's nested graph {} of "
                    "graph {} was not placed on it",
                    camel::runtime::toValue(number),
                    flatOrdinal[i],
                    flatOwner[i]));
        }
    }

    // The program number a callee of the body's own unit lands on: a declared graph at the base
    // plus its ordinal, an instance graph at the number its placement gave it, a nested graph at
    // the number its owner's placement gave it.
    const auto ownNumber = [&](const UnitBodyCallee &callee) -> GraphId {
        if (callee.segment == 0) {
            return callee.localId < declaredCount ? static_cast<GraphId>(first + callee.localId)
                                                  : kInvalidGraphId;
        }
        if (callee.segment == 1 && callee.localId < instanceCount) {
            return static_cast<GraphId>(instancePlacements[callee.localId].programGraphNumber);
        }
        if (callee.segment == 2) {
            if (callee.nestedOwner >= totalCount ||
                callee.localId >= flat[callee.nestedOwner]->nested.size()) {
                return kInvalidGraphId;
            }
            // A nested graph's flat id is the owner's table entry: the graph the owner writes at
            // that ordinal.
            const std::size_t nested = nestedFlatIds[callee.nestedOwner][callee.localId];
            return numbers[nested];
        }
        return kInvalidGraphId;
    };
    for (std::size_t i = 0; i < totalCount; ++i) {
        if (skipped[i]) {
            continue;
        }
        // An instance graph the program already holds is the program's own: its callee rows
        // describe the graph it was built with, and a nested graph written inside it takes no
        // number here, so no row of this body names a graph of this load. Those rows are not
        // checked or bound; the held graph keeps the callees it was built with.
        if (i < topCount && body.graphs[i].segment == 1 &&
            instancePlacements[body.graphs[i].localId].held) {
            continue;
        }
        const UnitBodyGraph &graph = *flat[i];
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

    std::vector<std::vector<GraphId>> refs(totalCount);
    std::vector<std::vector<camel::core::SymId>> refNames(totalCount);
    for (std::size_t i = 0; i < totalCount; ++i) {
        refs[i].reserve(flat[i]->callees.size());
        refNames[i].reserve(flat[i]->callees.size());
        for (std::size_t j = 0; j < flat[i]->callees.size(); ++j) {
            const UnitBodyCallee &callee = flat[i]->callees[j];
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
    // list: segment 0 first, then segment 1, then the nested graphs in pre-order. That is the same
    // order `numbers` is in.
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
    result.graphs.resize(totalCount, nullptr);
    std::vector<bool> loadedAlready(totalCount, false);
    for (std::size_t i = 0; i < topCount; ++i) {
        if (body.graphs[i].segment == 1 && instancePlacements[body.graphs[i].localId].held) {
            // The program already holds the instance's graph: the body's copy is the same instance,
            // so the graph the program holds is what this body's graph is.
            result.graphs[i] = program.graph(numbers[i]);
            loadedAlready[i] = true;
        }
    }
    // A function value in a graph's static area names a graph the target program has to hold when
    // the block is decoded. A block whose target is not bound yet answers `deferred` instead of a
    // refusal; the graphs are tried again once the rest of the body is bound, so a graph may name
    // a later graph of its unit. A pass that binds nothing leaves a cycle of function values, and
    // the body is refused with the reason the last pass reported. A nested graph is tried in the
    // same passes as the top-level graphs, so an owner may name a graph written inside it and a
    // nested graph may name its owner.
    // A by-name function constant names its graph through an environment-table key, and the
    // target program has to hold the graph the key names. The key resolves through the manifest
    // rows the program's tables are built from. A graph of this unit is bound by this load: the key
    // waits for the fill after the load, when the program holds every graph of the body and its
    // tables. A key whose graph another unit of the same load binds later, or a key whose row does
    // not name a held graph yet, waits the same way; the fill resolves it again and refuses it
    // naming the key if the program still holds no graph for it.
    auto unitBound   = std::make_shared<bool>(false);
    auto numbersCopy = std::make_shared<std::vector<GraphId>>(numbers);
    std::function<camel::runtime::GraphNameTarget(camel::core::SymId)> resolveName;
    if (envNameNumber) {
        resolveName = [&program, numbersCopy, unitBound, envNameNumber](
                          camel::core::SymId name) -> camel::runtime::GraphNameTarget {
            camel::runtime::GraphNameTarget target;
            const auto number = envNameNumber(camel::core::symbolText(name));
            target.known      = true;
            if (!number.has_value() || *number == 0) {
                target.pending = true;
                return target;
            }
            const GraphId targetId = static_cast<GraphId>(*number);
            // The number the tables name the key's graph by, even while the graph is not bound: a
            // declaration fact written by the table key names this number as the block is read
            // (graph_block.h, "The declaration facts"). A function constant still waits.
            target.number = targetId;
            if (!*unitBound && std::find(numbersCopy->begin(), numbersCopy->end(), targetId) !=
                                   numbersCopy->end()) {
                target.pending = true;
                return target;
            }
            if (program.graph(targetId) == nullptr) {
                target.pending = true;
                return target;
            }
            target.graph = targetId;
            return target;
        };
    }
    std::size_t pending = 0;
    for (std::size_t i = 0; i < totalCount; ++i) {
        pending += loadedAlready[i] || skipped[i] ? 0u : 1u;
    }
    while (pending > 0) {
        std::size_t progress = 0;
        std::string cycle;
        for (std::size_t i = 0; i < totalCount; ++i) {
            if (loadedAlready[i] || skipped[i]) {
                continue;
            }
            GraphBlockLoadContext context;
            context.program = &program;
            context.id      = numbers[i];
            context.refs    = std::span<const GraphId>(refs[i].data(), refs[i].size());
            context.refNames =
                std::span<const camel::core::SymId>(refNames[i].data(), refNames[i].size());
            context.resolveLocal = resolveLocal;
            context.unitRoot     = unitRoot;
            context.typeTable =
                std::span<const camel::core::type::TypeId>(typeIds.data(), typeIds.size());
            context.operatorTable =
                std::span<const std::uint32_t>(operatorIds.data(), operatorIds.size());
            // A unit body's blocks name operators by their local indices in the body's operator
            // table, and the loader reads them that way whatever the table holds. An empty table
            // holds no operator, so a block that names an operator node is refused: the writer
            // always writes the table beside the blocks that use it. A bare block, whose ids are
            // its writer's own, is loaded by the entry that owns them and leaves
            // `operatorsFromBody` false.
            context.operatorsFromBody = true;
            // A body with an origin table carries origin maps for its graphs; a body written
            // before the table existed has none and keeps the graph format's origin-free load. A
            // caller that passes ids for a body with no origins still binds the empty maps.
            context.originsFromBody     = !body.origins.empty() || !originIds.empty();
            context.originIds           = originIds;
            context.nodeOrigins         = flat[i]->nodeOrigins;
            context.regionOrigins       = flat[i]->regionOrigins;
            context.deferFunctionTarget = []() {};
            context.functionTable       = functionTable;
            context.resolveFunctionName = resolveName;
            GraphBlockLoad loaded       = camel::runtime::loadGraphBlock(flat[i]->block, context);
            if (loaded.loaded) {
                result.graphs[i] = loaded.graph;
                for (camel::runtime::GraphBlockDeferredFunctionValue &pending :
                     loaded.deferredFunctionValues) {
                    result.deferredFunctionValues.push_back(std::move(pending));
                }
                loadedAlready[i] = true;
                ++progress;
                continue;
            }
            if (loaded.deferred) {
                if (cycle.empty()) {
                    cycle = std::format("the body's graph {}: {}", i, loaded.detail);
                }
                continue;
            }
            return refuse(std::format("the body's graph {}: {}", i, loaded.detail));
        }
        if (progress == 0) {
            return refuse(
                std::format(
                    "{} (no graph of the unit that is still unbound can supply it: the body's "
                    "function values name a graph this load has not bound, or name each other in a "
                    "cycle)",
                    cycle.empty() ? std::string("the body's graphs defer each other") : cycle));
        }
        pending = 0;
        for (std::size_t i = 0; i < totalCount; ++i) {
            pending += loadedAlready[i] || skipped[i] ? 0u : 1u;
        }
    }
    // Every graph of the body is bound: a by-name function constant of a later graph of this unit
    // resolves now, when the fill after the load asks the resolver again.
    *unitBound = true;

    // A by-value entry of a graph's reference table holds the target graph, and a target the
    // unit binds later is not there when the block is built: the resolver answers null for it.
    // Bind those entries once every graph of the unit is bound -- and before the checks that read
    // them -- from the target program's table, which holds the unit's graphs and the ones the
    // caller resolved from other units. A by-name entry holds no graph and stays as it is. A held
    // instance's graph is the program's already: its references were resolved when it was loaded or
    // built, and this body's copy of its callee list does not name them. A nested graph under a
    // held instance is not loaded and has no references to bind.
    for (std::size_t i = 0; i < totalCount; ++i) {
        if (skipped[i]) {
            continue;
        }
        if (i < topCount && body.graphs[i].segment == 1 &&
            instancePlacements[body.graphs[i].localId].held) {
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

    // The body's `subGraphs` list records, for each graph, the graphs it writes inside itself in
    // the order the source built them. The block carries the reference roles, and the block loader
    // sets the graph's cold `subGraphs` list from its role-0 references, which is the answer a
    // graph built from source gives; so the load only checks the record's list against the graphs
    // it placed. A held instance's graph keeps its own list, and a nested graph under a held
    // instance is not loaded.
    for (std::size_t i = 0; i < totalCount; ++i) {
        if (skipped[i]) {
            continue;
        }
        if (i < topCount && body.graphs[i].segment == 1 &&
            instancePlacements[body.graphs[i].localId].held) {
            continue;
        }
        for (const UnitBodySubGraph &sub : flat[i]->subGraphs) {
            if (sub.kind == 0) {
                const std::size_t flatId =
                    sub.segment == 0 ? sub.localId : declaredCount + sub.localId;
                if (flatId >= totalCount || !camel::runtime::isValid(numbers[flatId])) {
                    return refuse(
                        std::format(
                            "the body's graph {} lists top-level graph {} of segment {}, which the "
                            "load placed nowhere",
                            i,
                            sub.localId,
                            sub.segment));
                }
                continue;
            }
            if (sub.localId >= nestedFlatIds[i].size()) {
                return refuse(
                    std::format(
                        "the body's graph {} lists nested graph {}, which it does not hold",
                        i,
                        sub.localId));
            }
            const std::size_t flatId = nestedFlatIds[i][sub.localId];
            if (!camel::runtime::isValid(numbers[flatId])) {
                return refuse(
                    std::format(
                        "the body's graph {} lists nested graph {}, which the load placed nowhere",
                        i,
                        sub.localId));
            }
        }
    }

    // The call and edge checks read the callees, so they run after every graph of the unit is
    // bound. A failure here names the graph the validator reported.
    for (std::size_t i = 0; i < totalCount; ++i) {
        if (skipped[i]) {
            continue;
        }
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
