// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/cache/unit_link.h"

#include "camel/compile/cache/unit_body_load.h"
#include "camel/compile/cache/unit_interface.h"
#include "camel/core/graph_id.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <span>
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
        numberings.push_back(std::move(numbering));
    }
    return numberings;
}

UnitLinkResult linkUnitBodyIntoProgram(
    const UnitBody &body, GraphId firstGraphId, GraphId unitRoot, Program &program,
    LoadedUnits &loaded, std::span<const UnitNumbering> otherUnits,
    const camel::core::type::StableTypeContext *typeContext,
    std::span<const std::uint32_t> originIds) {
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
    const std::uint64_t first = camel::runtime::toValue(firstGraphId);
    if (first + count - 1 > std::numeric_limits<std::uint32_t>::max()) {
        return refuse("the unit's graph range runs past the program's graph numbers");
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
        if (entry.localId >= count) {
            return refuse(
                "the interface names graph " + std::to_string(entry.localId) + " of '" +
                entry.module + "', and the body holds " + std::to_string(count) + " graph(s)");
        }
        const std::string key = unitExportKey(entry.module, entry.name, entry.signature);
        const GraphId graph   = static_cast<GraphId>(first + entry.localId);
        if (!exports.emplace(key, graph).second) {
            return refuse(
                "the interface names '" + entry.module + "::" + entry.name +
                "' with the signature '" + entry.signature + "' twice");
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        const GraphId id = static_cast<GraphId>(first + i);
        if (program.graph(id) != nullptr) {
            return refuse(
                std::format(
                    "the target program already holds graph {}",
                    camel::runtime::toValue(id)));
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
    self.graphCount       = static_cast<std::uint32_t>(count);
    self.firstGraphNumber = camel::runtime::toValue(firstGraphId);
    units.push_back(std::move(self));

    std::vector<std::vector<UnitBodyCalleeTarget>> resolved;
    std::string why;
    if (!resolveUnitBody(body, units, resolved, why)) {
        return refuse(std::move(why));
    }
    for (std::size_t i = 0; i < count; ++i) {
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
        originIds);
    if (!load.loaded) {
        return refuse(std::move(load.detail));
    }

    LoadedUnit row;
    row.moduleKey    = body.unit;
    row.graphCount   = static_cast<std::uint32_t>(count);
    row.firstGraphId = firstGraphId;
    row.exports      = std::move(exports);
    row.graphs.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (load.graphs[i] == nullptr || load.graphs[i]->id() != static_cast<GraphId>(first + i)) {
            return refuse(std::format("the body's graph {} did not take its reserved number", i));
        }
        row.graphs.push_back(load.graphs[i]->id());
    }
    if (!loaded.add(row, why)) {
        return refuse(std::move(why));
    }

    UnitLinkResult result;
    result.linked = true;
    result.unit   = std::move(row);
    result.graphs = std::move(load.graphs);
    return result;
}

} // namespace camel::compile::cache