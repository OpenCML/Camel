// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The environment tables of one program, built from the unit manifests the builder already holds
// and the graphs the program installed. The tables describe; they add no graph, node or binding.

#include "builder.h"

#include "camel/compile/gir/rule_templates.h"
#include "camel/core/mm.h"
#include "camel/graph/draft_view.h"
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

    // A function value carries the table of the module its graph belongs to. The graph's creator
    // records that module at creation; the manifest's graph rows fill in only the graphs a loaded
    // body brought in, whose creator did not run in this builder. A freshly built graph with no
    // creation record keeps no table and is reported below rather than guessed from its row.
    std::unordered_map<camel::runtime::GraphId, std::string> graphModules;
    for (const UnitManifest &unit : manifest.units) {
        for (const UnitManifest::GraphRow &row : unit.graphs) {
            if (!row.installed || row.programId == 0 || !row.fromCache) {
                continue;
            }
            std::string module;
            if (row.kind == "instance") {
                // An instance a loaded body brought in keeps its template module's table.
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
    // The graph's creator states the module whose table its body reads its names in; the encoder
    // hands that record to the program with the runtime graph id, whichever program the graph is
    // encoded into, so this reader asks the program's record and not a builder's compile-time id.
    // Loaded bodies have no creation record in this program and keep the manifest row's module.
    for (const auto &[graphId, module] : program.graphTableModules()) {
        if (program.graph(graphId) != nullptr && manifest.moduleTables.contains(module)) {
            graphModules[graphId] = module;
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
    // A graph whose runtime body is made after the tables are built still names its direct callees
    // in the draft the program will encode: its table must reach the modules those names live in.
    for (const UnitManifest &unit : manifest.units) {
        for (const UnitManifest::GraphRow &row : unit.graphs) {
            if (!row.installed || row.programId == 0 || row.graph == nullptr) {
                continue;
            }
            const auto owner =
                graphModules.find(static_cast<camel::runtime::GraphId>(row.programId));
            if (owner == graphModules.end()) {
                continue;
            }
            const camel::graph::DraftGraphAdapter view(
                row.graph->view(),
                [&program](camel::runtime::GraphId id) -> const camel::graph::Graph * {
                    return static_cast<const camel::graph::Graph *>(program.graph(id));
                });
            for (const camel::graph::NodeRef ref : view.nodes()) {
                const camel::graph::CalleeRef callee = view.calleeOf(ref);
                if (callee.kind != camel::graph::CalleeRef::Kind::Name) {
                    continue;
                }
                const std::string target = moduleOfEntryKey(camel::core::symbolText(callee.name));
                if (target.empty() || target == owner->second ||
                    !manifest.moduleTables.contains(target)) {
                    continue;
                }
                builder.addImport(owner->second, target);
            }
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
    // The root of the entry program belongs to the module the entry unit is written in: its table
    // is recorded here, where the program is made, and not derived from the declarations it holds.
    // A library's program of its own has no entry unit of the program kind: its root belongs to
    // the module whose function its entry is.
    if (camel::runtime::GCGraph *root = program.root(); root != nullptr) {
        bool rootRecorded = false;
        for (const auto &unit : manifest.units) {
            if (!unit.entry) {
                continue;
            }
            if (const camel::runtime::EnvTable *table = tables->table(unit.moduleKey)) {
                graphTables.emplace(root->id(), table);
                rootRecorded = true;
            }
            break;
        }
        if (!rootRecorded && buildsLibraryProgram()) {
            if (const camel::runtime::EnvTable *table = tables->table(libraryProgramModuleKey())) {
                graphTables.emplace(root->id(), table);
            }
        }
    }
    std::vector<std::string> missingTables;
    for (const camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph != nullptr && !graphTables.contains(graph->id())) {
            missingTables.push_back(
                "graph '" + graph->name() + "' (#" +
                std::to_string(camel::runtime::toValue(graph->id())) + ")");
        }
    }
    if (!missingTables.empty()) {
        std::string message =
            "Internal error: " + std::to_string(missingTables.size()) + " graph(s) of program '" +
            (program.root() != nullptr ? program.root()->name() : std::string("<none>")) +
            "' have no table recorded: their creator did not state the module whose table their "
            "body reads its names in:";
        for (const std::string &one : missingTables) {
            message += "\n  " + one;
        }
        GUARD(false, message);
    }
    program.setEnvTables(tables);
    program.setGraphEnvTables(std::move(graphTables));
    // Every by-name call in an instance body (and in every graph of the program, which is where a
    // nested subgraph of such a body is read) has an item in the table its own graph reads its
    // names in. The program's table-wide fallback does not hide a miss here: a call that resolves
    // only through another table is still missing from the body's own table. All misses are
    // reported together so one build names every gap.
    std::vector<std::string> missingCalls;
    for (const camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph == nullptr || !graph->hasNodePayload()) {
            continue;
        }
        const camel::runtime::EnvTable *table = program.recordedTable(graph);
        if (table == nullptr) {
            continue;
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const camel::core::SymId name = graph->calleeNameOf(it.ref());
            if (name == camel::core::kEmptySym) {
                continue;
            }
            const std::string_view key = camel::core::symbolText(name);
            if (table->lookup(key) == nullptr) {
                missingCalls.push_back(
                    "graph '" + graph->name() + "' (#" +
                    std::to_string(camel::runtime::toValue(graph->id())) + ") in table '" +
                    table->moduleKey() + "' calls '" + std::string(key) + "'");
            }
        }
    }
    if (!missingCalls.empty()) {
        std::string message =
            "Internal error: " + std::to_string(missingCalls.size()) +
            " by-name call(s) of program '" +
            (program.root() != nullptr ? program.root()->name() : std::string("<none>")) +
            "' have no item in their own table:";
        for (const std::string &one : missingCalls) {
            message += "\n  " + one;
        }
        GUARD(false, message);
    }
    // A rule instance is built from the rule's sides, and the table those sides resolve names in
    // is the table of the program that built them. The builder that holds the rule is this
    // program's builder or one of its unit builders; when this program takes its tables in, the
    // rule records the module's table, so an instance reads the table it was declared with
    // instead of looking one up among the programs already published.
    if (context_ != nullptr) {
        for (const auto &entry : genericRuleTable(*context_)) {
            if (entry == nullptr || entry->homeTable != nullptr) {
                continue;
            }
            const camel::runtime::EnvTable *home = tables->table(entry->moduleKey);
            if (home == nullptr) {
                continue;
            }
            const void *ruleOwner = entry->owner;
            bool inThisProgram    = ruleOwner == static_cast<const void *>(this);
            if (!inThisProgram) {
                for (const auto &slot : program_->unitBuilders_) {
                    if (static_cast<const void *>(slot.second.get()) == ruleOwner) {
                        inThisProgram = true;
                        break;
                    }
                }
            }
            if (inThisProgram) {
                entry->homeTable = home;
                materializeDeferredRuleInstances(*context_, *entry);
            }
        }
    }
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