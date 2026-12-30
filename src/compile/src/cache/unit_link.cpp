// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/cache/unit_link.h"

#include "camel/compile/cache/unit_body_load.h"
#include "camel/compile/cache/unit_interface.h"
#include "camel/core/graph_id.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::compile::cache {
namespace {

using camel::runtime::GCGraph;
using camel::runtime::GraphId;
using camel::runtime::kInvalidGraphId;
using camel::runtime::Program;

UnitLinkResult refuse(std::string detail) {
    UnitLinkResult result;
    result.detail = std::move(detail);
    return result;
}

} // namespace

const LoadedUnit *LoadedUnits::find(std::string_view moduleKey) const {
    const auto found = units_.find(moduleKey);
    return found == units_.end() ? nullptr : &found->second;
}

bool LoadedUnits::add(LoadedUnit unit, std::string &detail) {
    if (unit.moduleKey.empty()) {
        detail = "a loaded unit has no module key";
        return false;
    }
    if (units_.contains(unit.moduleKey)) {
        detail = "the program already holds a unit named '" + unit.moduleKey + "'";
        return false;
    }
    if (unit.graphCount != unit.graphs.size()) {
        detail = "unit '" + unit.moduleKey + "' says it has " + std::to_string(unit.graphCount) +
                 " graph(s) and its table holds " + std::to_string(unit.graphs.size());
        return false;
    }
    std::uint64_t first = 0;
    if (unit.graphCount == 0) {
        if (camel::runtime::isValid(unit.firstGraphId)) {
            detail = "unit '" + unit.moduleKey + "' names a first graph but holds no graph";
            return false;
        }
    } else {
        if (!camel::runtime::isValid(unit.firstGraphId)) {
            detail = "unit '" + unit.moduleKey + "' holds graphs but names no first graph";
            return false;
        }
        first = camel::runtime::toValue(unit.firstGraphId);
        if (first + unit.graphCount - 1 > std::numeric_limits<std::uint32_t>::max()) {
            detail = "unit '" + unit.moduleKey + "' runs past the program's graph numbers";
            return false;
        }
        for (std::size_t i = 0; i < unit.graphs.size(); ++i) {
            if (unit.graphs[i] != static_cast<GraphId>(first + i)) {
                detail = "unit '" + unit.moduleKey + " graph " + std::to_string(i) +
                         " does not take its reserved number";
                return false;
            }
        }
    }
    {
        std::uint64_t firstDeclared = 0;
        if (unit.graphCount != 0) {
            firstDeclared = camel::runtime::toValue(unit.firstGraphId);
        }
        std::unordered_set<std::uint32_t> seen;
        for (const std::uint32_t number : unit.instanceGraphNumbers) {
            if (number == 0) {
                detail = "unit '" + unit.moduleKey + "' names an instance graph with no number";
                return false;
            }
            if (!seen.insert(number).second) {
                detail = "unit '" + unit.moduleKey + "' names instance graph " +
                         std::to_string(number) + " twice";
                return false;
            }
            if (unit.graphCount != 0 && number >= firstDeclared &&
                number < firstDeclared + unit.graphCount) {
                detail = "unit '" + unit.moduleKey + "' names instance graph " +
                         std::to_string(number) + " inside its declared graph range";
                return false;
            }
        }
    }
    for (const auto &[name, graph] : unit.exports) {
        if (name.empty()) {
            detail = "unit '" + unit.moduleKey + "' names an export with no name";
            return false;
        }
        if (!camel::runtime::isValid(graph)) {
            detail = "unit '" + unit.moduleKey + "' names export '" + name + "' as no graph";
            return false;
        }
        if (unit.graphCount == 0) {
            detail = "unit '" + unit.moduleKey + "' names export '" + name + "' as graph " +
                     std::to_string(camel::runtime::toValue(graph)) +
                     ", and the unit holds no graph";
            return false;
        }
        const std::uint64_t number = camel::runtime::toValue(graph);
        if (number < first || number >= first + unit.graphCount) {
            detail = "unit '" + unit.moduleKey + "' names export '" + name + "' as graph " +
                     std::to_string(number) + ", outside its row of graphs " +
                     std::to_string(first) + ".." + std::to_string(first + unit.graphCount - 1);
            return false;
        }
    }
    const std::string key = unit.moduleKey;
    units_.emplace(key, std::move(unit));
    return true;
}

std::vector<UnitNumbering> LoadedUnits::numberings() const {
    std::vector<UnitNumbering> numberings;
    numberings.reserve(units_.size());
    for (const auto &[key, unit] : units_) {
        UnitNumbering numbering;
        numbering.moduleKey        = key;
        numbering.graphCount       = unit.graphCount;
        numbering.firstGraphNumber = camel::runtime::toValue(unit.firstGraphId);
        numbering.instanceGraphNumbers = unit.instanceGraphNumbers;
        numberings.push_back(std::move(numbering));
    }
    return numberings;
}

UnitLinkResult linkUnitBodyIntoProgram(
    const UnitBody &body, GraphId firstGraphId, GraphId unitRoot, Program &program,
    LoadedUnits &loaded, std::span<const UnitNumbering> otherUnits,
    const camel::core::type::StableTypeContext *typeContext,
    std::span<const std::uint32_t> originIds,
    std::span<const UnitBodyInstancePlacement> instancePlacements,
    std::span<const std::uint32_t> nestedGraphNumbers,
    const camel::runtime::EnvTable *functionTable,
    std::function<std::optional<std::uint32_t>(std::string_view)> envNameNumber) {
    if (body.unit.empty()) {
        return refuse("the body names no unit");
    }
    if (!camel::runtime::isValid(firstGraphId)) {
        return refuse("no first graph number was given");
    }
    if (!camel::runtime::isValid(unitRoot) || program.graph(unitRoot) == nullptr) {
        return refuse("the unit root is not a graph of the target program");
    }
    if (body.graphs.empty()) {
        return refuse("the body holds no graphs");
    }
    if (loaded.find(body.unit) != nullptr) {
        return refuse("the program already holds a unit named '" + body.unit + "'");
    }
    const std::size_t count = body.graphs.size();
    if (count > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the body holds more graphs than a program number can name");
    }
    // Segment 0 is the unit's declared graphs, one stretch from the base; segment 1 is its instance
    // graphs, each at the number its placement names.
    std::size_t declaredCount = 0;
    std::size_t instanceCount = 0;
    for (const UnitBodyGraph &graph : body.graphs) {
        if (graph.segment == 0) {
            if (instanceCount != 0) {
                return refuse("the body stores a declared graph after an instance graph");
            }
            ++declaredCount;
        } else if (graph.segment == 1) {
            ++instanceCount;
        } else {
            return refuse(
                std::format(
                    "the body's graph names segment {}; a body holds declared and instance graphs",
                    graph.segment));
        }
    }
    if (instancePlacements.size() != instanceCount) {
        return refuse(
            std::format(
                "the body holds {} instance graph(s) and the caller placed {}",
                instanceCount,
                instancePlacements.size()));
    }
    const std::uint64_t first = camel::runtime::toValue(firstGraphId);
    if (declaredCount != 0 &&
        first + declaredCount - 1 > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the unit's declared graph range runs past the program's graph numbers");
    }
    if (body.interfaceBytes.empty()) {
        return refuse("the body carries no interface");
    }
    UnitInterface iface;
    std::string interfaceWhy;
    if (!decodeUnitInterface(body.interfaceBytes, iface, interfaceWhy)) {
        return refuse("the body's interface is not one this format writes: " + interfaceWhy);
    }
    std::map<std::string, GraphId> exports;
    for (const UnitInterfaceEntry &entry : iface.entries) {
        if (entry.module != body.unit) {
            return refuse(
                "the interface names module '" + entry.module + "' and the body is '" + body.unit +
                "'");
        }
        if (entry.localId >= declaredCount) {
            return refuse(
                "the interface names graph " + std::to_string(entry.localId) + " of '" +
                entry.module + "', and the unit declares " + std::to_string(declaredCount) +
                " graph(s)");
        }
        const std::string key = unitExportKey(entry.module, entry.name, entry.signature);
        const GraphId graph   = static_cast<GraphId>(first + entry.localId);
        if (!exports.emplace(key, graph).second) {
            return refuse(
                "the interface names '" + entry.module + "::" + entry.name +
                "' with the signature '" + entry.signature + "' twice");
        }
    }
    for (std::size_t i = 0; i < declaredCount; ++i) {
        const GraphId id = static_cast<GraphId>(first + i);
        if (program.graph(id) != nullptr) {
            return refuse(
                std::format(
                    "the target program already holds graph {}",
                    camel::runtime::toValue(id)));
        }
    }
    {
        std::unordered_set<std::uint32_t> placed;
        for (const UnitBodyInstancePlacement &placement : instancePlacements) {
            if (placement.programGraphNumber == 0) {
                return refuse("an instance graph is placed on no number");
            }
            if (!placed.insert(placement.programGraphNumber).second) {
                return refuse(
                    std::format(
                        "two instance graphs are placed on number {}",
                        placement.programGraphNumber));
            }
            const camel::runtime::GCGraph *there =
                program.graph(static_cast<GraphId>(placement.programGraphNumber));
            if (placement.held) {
                if (there == nullptr) {
                    return refuse(
                        std::format(
                            "an instance graph is held at number {}, and the target program holds "
                            "no such graph",
                            placement.programGraphNumber));
                }
            } else if (there != nullptr) {
                return refuse(
                    std::format(
                        "the target program already holds graph {}",
                        placement.programGraphNumber));
            }
        }
    }

    std::vector<UnitNumbering> units = loaded.numberings();
    for (const UnitNumbering &numbering : otherUnits) {
        if (numbering.moduleKey.empty()) {
            return refuse("a unit numbering has no module key");
        }
        const auto duplicate =
            std::find_if(units.begin(), units.end(), [&](const UnitNumbering &unit) {
                return unit.moduleKey == numbering.moduleKey;
            });
        if (duplicate != units.end()) {
            return refuse("the program numbers unit '" + numbering.moduleKey + "' twice");
        }
        units.push_back(numbering);
    }
    for (const UnitNumbering &numbering : units) {
        if (numbering.moduleKey == body.unit) {
            return refuse("the program numbers unit '" + body.unit + "' twice");
        }
    }
    UnitNumbering self;
    self.moduleKey        = body.unit;
    self.graphCount       = static_cast<std::uint32_t>(declaredCount);
    self.firstGraphNumber = camel::runtime::toValue(firstGraphId);
    self.instanceGraphNumbers.reserve(instanceCount);
    for (const UnitBodyInstancePlacement &placement : instancePlacements) {
        self.instanceGraphNumbers.push_back(placement.programGraphNumber);
    }
    units.push_back(std::move(self));

    std::vector<std::vector<UnitBodyCalleeTarget>> resolved;
    std::string why;
    if (!resolveUnitBody(body, units, resolved, why, nestedGraphNumbers)) {
        return refuse(std::move(why));
    }
    for (std::size_t i = 0; i < resolved.size(); ++i) {
        for (const UnitBodyCalleeTarget &target : resolved[i]) {
            // A by-name callee names a table entry, not a graph number; its target is found
            // through the tables when they are attached, not in this unit's numbering.
            if (target.named || target.moduleKey == body.unit) {
                continue;
            }
            const GraphId targetId = static_cast<GraphId>(target.programGraphNumber);
            if (program.graph(targetId) == nullptr) {
                return refuse(
                    std::format(
                        "the body's graph {} calls unit '{}' graph {}, and graph {} is not in the "
                        "target program",
                        i,
                        target.moduleKey,
                        target.localId,
                        target.programGraphNumber));
            }
        }
    }

    UnitBodyLoadResult load = loadUnitBodyIntoProgram(
        body,
        firstGraphId,
        program,
        unitRoot,
        std::span<const std::vector<UnitBodyCalleeTarget>>(resolved.data(), resolved.size()),
        typeContext,
        originIds,
        true,
        instancePlacements,
        nestedGraphNumbers,
        functionTable,
        std::move(envNameNumber));
    if (!load.loaded) {
        return refuse(std::move(load.detail));
    }

    LoadedUnit row;
    row.moduleKey    = body.unit;
    row.graphCount   = static_cast<std::uint32_t>(declaredCount);
    row.firstGraphId = firstGraphId;
    row.exports      = std::move(exports);
    row.graphs.reserve(declaredCount);
    for (std::size_t i = 0; i < declaredCount; ++i) {
        if (load.graphs[i] == nullptr || load.graphs[i]->id() != static_cast<GraphId>(first + i)) {
            return refuse(std::format("the body's graph {} did not take its reserved number", i));
        }
        row.graphs.push_back(load.graphs[i]->id());
    }
    row.instanceGraphNumbers.reserve(instanceCount);
    for (std::size_t i = declaredCount; i < count; ++i) {
        if (load.graphs[i] == nullptr ||
            load.graphs[i]->id() !=
                static_cast<GraphId>(
                    instancePlacements[body.graphs[i].localId].programGraphNumber)) {
            return refuse(
                std::format(
                    "the body's instance graph {} did not take its instance table number",
                    body.graphs[i].localId));
        }
        row.instanceGraphNumbers.push_back(camel::runtime::toValue(load.graphs[i]->id()));
    }
    if (!loaded.add(row, why)) {
        return refuse(std::move(why));
    }

    UnitLinkResult result;
    result.linked = true;
    result.unit   = std::move(row);
    result.graphs = std::move(load.graphs);
    result.deferredFunctionValues = std::move(load.deferredFunctionValues);
    return result;
}

} // namespace camel::compile::cache