// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The environment tables of one program, built from the unit manifests the builder already holds
// and the graphs the program installed. The tables describe; they add no graph, node or binding.

#include "builder.h"

#include "camel/core/mm.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "runtime/graph_validate.h"

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::compile::gir {

namespace {

[[noreturn]] void fail(const std::string &what) {
    throw std::logic_error("environment table: " + what);
}

camel::runtime::GCGraph *graphOf(const camel::runtime::Program &program, std::uint32_t programId) {
    return program.graph(static_cast<camel::runtime::GraphId>(programId));
}

/// The module a by-name entry key names: the first length-prefixed field of the encoded key.
std::string moduleOfEntryKey(std::string_view encoded) {
    const std::size_t colon = encoded.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        return {};
    }
    std::size_t length = 0;
    for (std::size_t i = 0; i < colon; ++i) {
        const char digit = encoded[i];
        if (digit < '0' || digit > '9') {
            return {};
        }
        length = length * 10 + static_cast<std::size_t>(digit - '0');
    }
    if (colon + 1 + length > encoded.size()) {
        return {};
    }
    return std::string(encoded.substr(colon + 1, length));
}

std::string functionName(std::string_view module, std::string_view qualifiedName) {
    return "function '" + std::string(qualifiedName) + "' of module '" + std::string(module) + "'";
}

std::string instanceName(const Builder::UnitManifest::InstanceRow &row) {
    return "instance '" + row.instanceName + "' of template '" + row.templateQualifiedName +
           "' in module '" + row.module + "'";
}

} // namespace

std::unordered_map<std::string, DraftGraphBuilder *>
Builder::environmentGraphsByKey(bool tableEntriesOnly) {
    std::unordered_map<std::string, DraftGraphBuilder *> graphs;
    if (program_ == nullptr) {
        return graphs;
    }
    // A key this map names but the manifest has no row for -- an instance whose owner is not a
    // unit of this program -- is a call no table can resolve, so it stays by value and the graph
    // keeps the graph id it was built with.
    ProgramManifest manifest;
    if (tableEntriesOnly) {
        manifest = programManifest();
    }
    const auto identityOf = [&](const camel::core::module::Module *module,
                                std::string_view fallback) -> std::string {
        return module != nullptr && context_ != nullptr ? context_->moduleIdentity(*module)
                                                        : std::string(fallback);
    };
    for (const ModuleUnit *unit : program_->unitOrder_) {
        if (unit == nullptr || unit->module == nullptr) {
            continue;
        }
        const std::string moduleKey = identityOf(unit->module.get(), unit->module->name());
        std::unordered_map<std::string, std::uint32_t> overloadCounts;
        for (const auto &declaration : unit->declarations) {
            if (declaration == nullptr || declaration->graph == nullptr || declaration->isVar ||
                declaration->names.empty()) {
                continue;
            }
            const std::string name = declaration->names.front();
            if (name.empty()) {
                continue;
            }
            if (!camel::runtime::isValid(declaration->graph->graphId())) {
                continue;
            }
            const FunctionType *type    = declaration->graph->funcType();
            const std::string signature = type != nullptr ? type->toString() : std::string();
            const std::string overloadGroup =
                unit->module->qualifiedName(Reference(name)) + '\0' + signature;
            camel::runtime::EnvEntryKey key;
            key.module        = moduleKey;
            key.qualifiedName = unit->module->qualifiedName(Reference(name));
            key.signature     = signature;
            key.overload      = std::to_string(overloadCounts[overloadGroup]++);
            key.kind          = camel::runtime::EnvEntryKind::Plain;
            graphs.try_emplace(camel::runtime::envEntryKey(key), declaration->graph.get());
        }
    }
    for (const auto &record : program_->genericInstances_) {
        if (record.graph == nullptr || !camel::runtime::isValid(record.graph->graphId())) {
            continue;
        }
        std::string module;
        if (record.templateModule != nullptr) {
            module = identityOf(record.templateModule, record.templateModule->name());
        } else if (record.owner != nullptr && record.owner->module != nullptr) {
            module = identityOf(record.owner->module.get(), record.owner->module->name());
        }
        camel::runtime::EnvEntryKey key;
        key.module                = module;
        key.qualifiedName         = record.templateQualifiedName;
        key.signature             = record.templateSignature;
        key.overload              = record.templateOverload;
        key.typeArguments         = record.typeArgs;
        key.constArguments        = record.constArgs;
        key.expandedArguments     = record.expandedArgs;
        key.declarationIdentity   = record.declarationIdentity;
        key.enclosingInstance     = record.enclosingInstance;
        key.kind                  = camel::runtime::EnvEntryKind::Instance;
        const std::string encoded = camel::runtime::envEntryKey(key);
        if (tableEntriesOnly && !manifest.mergedInstances.contains(encoded)) {
            continue;
        }
        graphs.try_emplace(encoded, record.graph.get());
    }
    return graphs;
}

std::unordered_map<camel::runtime::GraphId, std::string> Builder::environmentKeysByGraph() {
    std::unordered_map<camel::runtime::GraphId, std::string> keys;
    for (const auto &[encoded, graph] : environmentGraphsByKey(true)) {
        if (graph != nullptr) {
            keys.try_emplace(graph->graphId(), encoded);
        }
    }
    return keys;
}

void Builder::buildEnvTables(camel::runtime::Program &program) {
    const ProgramManifest manifest = programManifest();
    camel::runtime::EnvTableSetBuilder builder;

    for (const auto &[moduleKey, table] : manifest.moduleTables) {
        (void)table;
        builder.addModule(moduleKey);
    }

    // The manifest names every top-level function a unit declares, and the program holds a graph
    // for each declared function: a unit's top-level functions are encoded whether or not anything
    // calls them, so a row normally names a graph of its own. A row the program has no graph for
    // is skipped here (it has no entry to name), and the check below refuses a skipped row whose
    // number an installed graph still refers to. A by-name read of a skipped name is a miss; the
    // resolver diagnoses the reference instead of a table guessing a graph.
    std::map<std::uint32_t, std::string> deadRows;
    const auto noteDead = [&](std::uint32_t programId, std::string what) {
        if (programId != 0) {
            deadRows.try_emplace(programId, std::move(what));
        }
    };

    for (const auto &[moduleKey, table] : manifest.moduleTables) {
        for (const UnitManifest::TableRow &row : table.functions) {
            if (!row.module.empty() && row.module != moduleKey) {
                fail(
                    "a function row of module '" + moduleKey + "' names module '" + row.module +
                    "'");
            }
            camel::runtime::GCGraph *graph = graphOf(program, row.programId);
            if (graph == nullptr) {
                noteDead(row.programId, functionName(moduleKey, row.qualifiedName));
                continue;
            }
            if (row.qualifiedName.empty() || row.signature.empty() || row.overload.empty()) {
                fail(
                    "a function row of module '" + moduleKey +
                    "' has no qualified name, signature or overload identity");
            }
            camel::runtime::EnvEntryKey key;
            key.module        = moduleKey;
            key.qualifiedName = row.qualifiedName;
            key.signature     = row.signature;
            key.overload      = row.overload;
            key.kind          = camel::runtime::EnvEntryKind::Plain;
            builder.addEntry(std::move(key), graph);
        }
    }

    for (const auto &[rowKey, row] : manifest.mergedInstances) {
        if (row.templateOverload.empty()) {
            fail(
                "an instance row for template '" + row.module + "::" + row.templateQualifiedName +
                "' has no template overload identity");
        }
        camel::runtime::EnvEntryKey key;
        key.module                = row.module;
        key.qualifiedName         = row.templateQualifiedName;
        key.signature             = row.templateSignature;
        key.overload              = row.templateOverload;
        key.typeArguments         = row.typeArgs;
        key.constArguments        = row.constArgs;
        key.expandedArguments     = row.expandedArgs;
        key.declarationIdentity   = row.declarationIdentity;
        key.enclosingInstance     = row.enclosingInstance;
        key.kind                  = camel::runtime::EnvEntryKind::Instance;
        const std::string encoded = camel::runtime::envEntryKey(key);
        if (encoded != row.key || encoded != rowKey) {
            fail(
                "an instance row for template '" + row.module + "::" + row.templateQualifiedName +
                "' does not carry its environment-table key");
        }
        if (!manifest.moduleTables.contains(row.module)) {
            fail(
                "an instance row names template module '" + row.module +
                "', which has no loaded unit table");
        }
        camel::runtime::GCGraph *graph = graphOf(program, row.programId);
        if (graph == nullptr) {
            // The same dead-row rule: an instance no graph of the program reaches has no entry
            // to name; a by-name read that asks for it misses and is diagnosed at the reference.
            noteDead(row.programId, instanceName(row));
            continue;
        }
        builder.addEntry(std::move(key), graph);
    }

    for (const UnitManifest &unit : manifest.units) {
        for (const UnitManifest::ModuleRef &ref : unit.imports) {
            if (ref.targetModule.empty() || ref.targetModule == unit.moduleKey) {
                continue;
            }
            if (!manifest.moduleTables.contains(ref.targetModule)) {
                // A target that is not a loaded unit has no table; its names resolve outside the
                // loaded module tables, so there is no target table to link.
                continue;
            }
            builder.addImport(unit.moduleKey, ref.targetModule);
        }
    }

    // Reachability removed a row's graph, so no entry can name it. It must also not be a target
    // an installed graph still calls: that would be a graph the program lost while a reference
    // to it stayed, and silently dropping the row would hide it.
    if (!deadRows.empty()) {
        for (const camel::runtime::GCGraph *graph : program.graphs()) {
            if (graph == nullptr) {
                continue;
            }
            for (const camel::runtime::GCGraph *targetGraph : graph->refs()) {
                if (targetGraph == nullptr) {
                    continue;
                }
                const auto dead = deadRows.find(camel::runtime::toValue(targetGraph->id()));
                if (dead != deadRows.end()) {
                    fail(
                        "the graph of '" + graph->name() + "' refers to " + dead->second +
                        ", whose row names no graph of the program");
                }
            }
        }
    }

    // A function value carries the table of the module its graph belongs to. The manifest's graph
    // rows are the module map: an instance belongs to its template's module, a function or a
    // lambda to the module that declares or owns it. A graph row that names no loaded table keeps
    // no table pointer; a by-name callee of such a graph diagnoses a miss rather than guess.
    std::unordered_map<camel::runtime::GraphId, std::string> graphModules;
    for (const UnitManifest &unit : manifest.units) {
        for (const UnitManifest::GraphRow &row : unit.graphs) {
            if (!row.installed || row.programId == 0) {
                continue;
            }
            std::string module;
            if (row.kind == "instance") {
                module = row.templateModule;
            } else {
                module = row.declaringModule;
                if (module.empty()) {
                    module = row.ownerModule;
                }
            }
            if (module.empty()) {
                module = unit.moduleKey;
            }
            if (manifest.moduleTables.contains(module)) {
                graphModules.emplace(static_cast<camel::runtime::GraphId>(row.programId), module);
            }
        }
    }
    // A table answers a by-name call through its own entries and its import links. The links the
    // manifest lists cover names written as imports and by-value references; a graph whose only
    // link to another module is a by-name call adds that module's table here.
    for (const camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph == nullptr || !graph->hasNodePayload()) {
            continue;
        }
        const auto owner = graphModules.find(graph->id());
        if (owner == graphModules.end()) {
            continue;
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const camel::core::SymId name = graph->calleeNameOf(it.ref());
            if (name == camel::core::kEmptySym) {
                continue;
            }
            const std::string target = moduleOfEntryKey(camel::core::symbolText(name));
            if (target.empty() || target == owner->second ||
                !manifest.moduleTables.contains(target)) {
                continue;
            }
            builder.addImport(owner->second, target);
        }
    }

    // The tables are objects of the graph space and the program does not carry the set until the
    // attach below; no collection may run between the build and the attach.
    camel::core::mm::NoCollectionScope noCollection;
    camel::runtime::EnvTableSet *tables = builder.build();
    if (tables == nullptr) {
        fail("the table set could not be built: " + builder.error());
    }
    std::unordered_map<camel::runtime::GraphId, const camel::runtime::EnvTable *> graphTables;
    for (const auto &[graphId, module] : graphModules) {
        const camel::runtime::EnvTable *table = tables->table(module);
        if (table != nullptr) {
            graphTables.emplace(graphId, table);
        }
    }
    program.setEnvTables(tables);
    program.setGraphEnvTables(std::move(graphTables));
    // The values made while the units were built name their module table; the tables exist only
    // now, so the values are bound to the table of the graph version they name before any reader
    // resolves through them.
    camel::runtime::rebindProgramFunctionValues(program);
    // A by-name direct call is resolved through the tables, and the tables exist only now, after
    // every unit (a cache hit included) has installed its graphs. A by-name miss is therefore
    // diagnosed here, against the program that is about to run, instead of being guessed at.
    for (camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph != nullptr) {
            camel::runtime::validateRuntimeGraphCalls(program, graph);
        }
    }
}

} // namespace camel::compile::gir